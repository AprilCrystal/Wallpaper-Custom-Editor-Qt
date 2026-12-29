// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// One explicitly identified player window. No display or desktop capture path.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace Capture = winrt::Windows::Graphics::Capture;
using winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;
using winrt::Windows::Graphics::SizeInt32;
using winrt::check_hresult;
using winrt::com_ptr;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto PixelFormat = winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized;
constexpr auto Period = 33'333'334ns;
constexpr int MaxEdge = 4096;
constexpr int PoolSize = 2;
using Header = std::array<uint64_t, 4>;
static_assert(std::endian::native == std::endian::little && sizeof(Header) == 32);

template<class UInt>
UInt decimal(std::wstring_view text)
{
    UInt value = 0;
    for (auto c : text) {
        if (c < L'0' || c > L'9') return 0;
        const auto digit = static_cast<UInt>(c - L'0');
        if (value > (std::numeric_limits<UInt>::max() - digit) / 10) return 0;
        value = value * 10 + digit;
    }
    return value;
}

bool validToken(std::wstring_view title)
{
    constexpr std::wstring_view prefix = L"WPE-Preview-";
    return title.starts_with(prefix) && title.size() == prefix.size() + 32 &&
        std::all_of(title.begin() + prefix.size(), title.end(), [](wchar_t c) {
            return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f');
        });
}

bool validPlayer(const std::wstring &path)
{
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
        !((path[0] >= L'a' && path[0] <= L'z') || (path[0] >= L'A' && path[0] <= L'Z')))
        return false;
    const auto file = path.c_str() + path.rfind(L'\\') + 1;
    return !_wcsicmp(file, L"wallpaper64.exe") || !_wcsicmp(file, L"wallpaper32.exe");
}

struct Target {
    HWND window;
    DWORD pid;
    std::wstring exe, title;
    // Keep the original process handle even if Windows subsequently recycles its PID.
    winrt::handle process;

    bool matches() const
    {
        DWORD owner = 0;
        if (!process || WaitForSingleObject(process.get(), 0) != WAIT_TIMEOUT ||
            !GetWindowThreadProcessId(window, &owner) || owner != pid || !IsWindowVisible(window))
            return false;
        wchar_t caption[64];
        if (GetWindowTextW(window, caption, 64) != static_cast<int>(title.size()) || title != caption)
            return false;
        wchar_t path[32768];
        DWORD length = 32768;
        return QueryFullProcessImageNameW(process.get(), 0, path, &length) &&
               CompareStringOrdinal(path, static_cast<int>(length), exe.c_str(), -1, TRUE) == CSTR_EQUAL;
    }
};

void checkSize(SizeInt32 size)
{
    if (size.Width <= 0 || size.Height <= 0 || size.Width > MaxEdge || size.Height > MaxEdge)
        throw std::runtime_error("The capture surface must be between 1 and 4096 pixels per axis");
}

struct Crop {
    UINT x, y, width, height;
    bool operator==(const Crop &) const = default;
};

// All rectangles use physical screen pixels. A moving or resizing window may
// have mismatched metrics for a frame. Never guess a border or send that frame.
std::optional<Crop> clientCrop(HWND window, SizeInt32 size)
{
    RECT bounds{}, client{};
    POINT origin{};
    auto sameSize = [&] {
        return bounds.right - bounds.left == size.Width && bounds.bottom - bounds.top == size.Height;
    };
    if (IsIconic(window) || !GetClientRect(window, &client) || !ClientToScreen(window, &origin))
        return {};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) ||
        !sameSize()) {
        if (!GetWindowRect(window, &bounds) || !sameSize()) return {};
    }
    const auto x = origin.x - bounds.left, y = origin.y - bounds.top;
    if (x < 0 || y < 0 || client.right <= 0 || client.bottom <= 0 ||
        client.right > size.Width - x || client.bottom > size.Height - y)
        return {};
    return Crop{UINT(x), UINT(y), UINT(client.right), UINT(client.bottom)};
}

class Readback {
public:
    Readback()
    {
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            device.put(), nullptr, context.put()));
    }

    IDirect3DDevice captureDevice() const
    {
        com_ptr<::IInspectable> result;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(), result.put()));
        return result.as<IDirect3DDevice>();
    }

    bool copy(const Capture::Direct3D11CaptureFrame &frame, Crop area)
    {
        using Access = ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;
        com_ptr<ID3D11Texture2D> texture;
        check_hresult(frame.Surface().as<Access>()->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.SampleDesc.Count != 1)
            throw std::runtime_error("Invalid capture texture format");
        // A queued surface can still have the previous allocation after
        // ContentSize and the HWND have already reached the new zoom level.
        if (desc.Width < area.x + area.width || desc.Height < area.y + area.height)
            return false;
        if (!staging || width != area.width || height != area.height) {
            width = area.width;
            height = area.height;
            D3D11_TEXTURE2D_DESC dest{};
            dest.Width = width;
            dest.Height = height;
            dest.MipLevels = dest.ArraySize = dest.SampleDesc.Count = 1;
            dest.Format = desc.Format;
            dest.Usage = D3D11_USAGE_STAGING;
            dest.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            staging = nullptr;
            check_hresult(device->CreateTexture2D(&dest, nullptr, staging.put()));
            packet.resize(sizeof(Header) + size_t(width) * height * 4);
        }
        const D3D11_BOX box{area.x, area.y, 0, area.x + width, area.y + height, 1};
        context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, texture.get(), 0, &box);
        D3D11_MAPPED_SUBRESOURCE data{};
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &data));
        const auto *source = static_cast<const uint8_t *>(data.pData);
        auto *dest = packet.data() + sizeof(Header);
        for (UINT row = 0; row < height; ++row) {
            std::memcpy(dest, source, width * 4);
            dest += width * 4;
            source += data.RowPitch;
        }
        context->Unmap(staging.get(), 0);
        return true;
    }

    void stamp(uint64_t ticks)
    {
        // Hash precisely the transmitted BGRA bytes, including alpha but excluding row padding.
        uint64_t hash = 14695981039346656037ULL;
        for (size_t i = sizeof(Header); i < packet.size(); ++i)
            hash = (hash ^ packet[i]) * 1099511628211ULL;
        const Header header{width, height, ticks, hash};
        std::memcpy(packet.data(), header.data(), sizeof(header));
    }

    std::vector<uint8_t> packet;
private:
    UINT width = 0, height = 0;
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> staging;
};

bool sendPacket(HANDLE pipe, const std::vector<uint8_t> &packet)
{
    size_t position = 0;
    while (position < packet.size()) {
        DWORD count = 0;
        if (!WriteFile(pipe, packet.data() + position, DWORD(packet.size() - position), &count, nullptr)) {
            const auto error = GetLastError();
            if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA || error == ERROR_PIPE_NOT_CONNECTED ||
                error == ERROR_OPERATION_ABORTED) return false;
            throw std::runtime_error("Cannot write captured frame to stdout");
        }
        if (!count) return false;
        position += count;
    }
    return true;
}

void stream(const Target &target, HANDLE pipe)
{
    if (!Capture::GraphicsCaptureSession::IsSupported())
        throw std::runtime_error("Windows.Graphics.Capture is unavailable");
    Readback reader;
    const auto device = reader.captureDevice();
    const auto factory = winrt::get_activation_factory<Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    Capture::GraphicsCaptureItem item{nullptr};
    if (!target.matches()) throw std::runtime_error("Player window does not match its launch arguments");
    check_hresult(factory->CreateForWindow(target.window, winrt::guid_of<Capture::GraphicsCaptureItem>(),
                                          winrt::put_abi(item)));
    auto size = item.Size();
    checkSize(size);
    auto pool = Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(device, PixelFormat, PoolSize, size);
    auto session = pool.CreateCaptureSession(item);
    session.IsCursorCaptureEnabled(false);
    auto closed = std::make_shared<std::atomic_bool>(false);
    const auto onClose = item.Closed(winrt::auto_revoke, [closed](auto &&, auto &&) { closed->store(true); });
    if (!target.matches()) throw std::runtime_error("Player window changed during capture setup");
    session.StartCapture();

    // Backpressure blocks only one synchronous write. Cancel it if the window
    // disappears while the reader is paused, with no unbounded packet queue.
    std::jthread monitor([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (*closed || !target.matches()) {
                closed->store(true);
                CancelIoEx(pipe, nullptr);
            }
            std::this_thread::sleep_for(100ms);
        }
    });
    auto next = Clock::now(), ping = next;
    uint64_t last = 0;
    int shortFrames = 0;
    while (!*closed) {
        std::this_thread::sleep_until(next);
        if (*closed) break;
        auto frame = pool.TryGetNextFrame();
        if (!frame) {
            if (Clock::now() >= ping) {
                DWORD ignored = 0;
                if (!WriteFile(pipe, "", 0, &ignored, nullptr)) break;
                ping = Clock::now() + 250ms;
            }
            std::this_thread::sleep_for(5ms);
            continue;
        }
        // Drain at most the other slot and prefer the newest available frame.
        if (auto newer = pool.TryGetNextFrame()) {
            frame.Close();
            frame = std::move(newer);
        }
        if (!target.matches()) break;
        const auto actual = frame.ContentSize();
        if (actual.Width != size.Width || actual.Height != size.Height) {
            frame.Close();
            if (IsIconic(target.window)) continue;
            checkSize(actual);
            pool.Recreate(device, PixelFormat, PoolSize, actual);
            size = actual;
            continue;
        }
        const auto crop = clientCrop(target.window, size);
        const auto ticks = frame.SystemRelativeTime().count();
        if (!crop || ticks <= 0 || uint64_t(ticks) <= last) {
            frame.Close();
            continue;
        }
        if (!reader.copy(frame, *crop)) {
            frame.Close();
            if (++shortFrames > 8) throw std::runtime_error("Capture surface did not reach client size");
            if (shortFrames % PoolSize == 0) pool.Recreate(device, PixelFormat, PoolSize, size);
            continue;
        }
        shortFrames = 0;
        frame.Close();
        reader.stamp(uint64_t(ticks));
        if (*closed || !target.matches()) break;
        if (crop != clientCrop(target.window, size)) continue;
        last = uint64_t(ticks);
        next = Clock::now() + Period;
        if (!sendPacket(pipe, reader.packet)) break;
        ping = next + 250ms;
    }
    monitor.request_stop();
    session.Close();
    pool.Close();
}
} // namespace

int wmain(int argc, wchar_t **argv)
try {
    if (argc != 5)
        throw std::runtime_error("Usage: wpe-capture <player.exe> <WPE-Preview-token> <pid> <hwnd>");
    std::wstring path(argv[1]);
    std::replace(path.begin(), path.end(), L'/', L'\\');
    const auto pid = decimal<DWORD>(argv[3]);
    const auto window = reinterpret_cast<HWND>(decimal<uintptr_t>(argv[4]));
    if (!validPlayer(path) || !validToken(argv[2]) || !pid || !window)
        throw std::runtime_error("Invalid player path, window token, PID or HWND");
    const Target target{window, pid, path, argv[2],
                        winrt::handle{OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)}};
    if (!target.matches()) throw std::runtime_error("Player window identity mismatch");
    const auto pipe = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!pipe || pipe == INVALID_HANDLE_VALUE || GetFileType(pipe) != FILE_TYPE_PIPE)
        throw std::runtime_error("Binary stdout must be connected to a pipe");
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) &&
        !AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        throw std::runtime_error("Cannot establish physical pixel coordinates");
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    stream(target, pipe);
    return 0;
} catch (const winrt::hresult_error &e) {
    std::fprintf(stderr, "Windows capture failed (HRESULT 0x%08x)\n", unsigned(e.code().value));
    return 1;
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
