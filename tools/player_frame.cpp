// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Developer test helper. Capture only the named Wallpaper Engine test pop-out.
// No desktop fallback or image files. Send coarse spatial statistics to the
// parent validator for comparison of the two independent project formats.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <vector>

using namespace winrt;
namespace Capture = winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;

static bool isTarget(HWND window, const wchar_t *exe, const wchar_t *name)
{
    if (!window || !IsWindowVisible(window)) return false;
    wchar_t caption[256]{};
    if (!GetWindowTextW(window, caption, 256) || wcscmp(caption, name)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) return false;
    wchar_t path[32768];
    DWORD size = 32768;
    return QueryFullProcessImageNameW(process.get(), 0, path, &size) && !_wcsicmp(path, exe);
}

static void measure(ID3D11DeviceContext *ctx, ID3D11Texture2D *copy, UINT w, UINT h)
{
    D3D11_MAPPED_SUBRESOURCE data{};
    check_hresult(ctx->Map(copy, 0, D3D11_MAP_READ, 0, &data));
    // Exclude the outer 12.5% on each side to avoid title bars and borders.
    std::cout << w << ' ' << h;
    for (int j = 0; j < 12; ++j) {
        for (int i = 0; i < 20; ++i) {
            unsigned sums[3]{}, n = 0;
            for (UINT y = h/8 + j*h*3/48; y < h/8 + (j+1)*h*3/48; y += 2) {
                auto *row = static_cast<const unsigned char *>(data.pData) + y*data.RowPitch;
                for (UINT x = w/8 + i*w*3/80; x < w/8 + (i+1)*w*3/80; x += 2) {
                    for (int c = 0; c < 3; ++c) sums[c] += row[4*x + 2-c];
                    ++n;
                }
            }
            for (const auto sum : sums) std::cout << ' ' << sum / std::max(n,1u);
        }
    }
    ctx->Unmap(copy, 0);
    std::cout << std::endl;
}

int wmain(int argc, wchar_t **argv)
try {
    const bool series = argc == 4 && !wcscmp(argv[3], L"--series");
    if ((argc != 3 && !series) || wcsncmp(argv[2], L"WPE-Verify-", 11)) return 2;
    const wchar_t *file = wcsrchr(argv[1], L'\\');
    if (!file || (_wcsicmp(file+1, L"wallpaper64.exe") && _wcsicmp(file+1, L"wallpaper32.exe"))) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    init_apartment(apartment_type::multi_threaded);
    const HWND window = FindWindowW(nullptr, argv[2]);
    if (!isTarget(window, argv[1], argv[2])) return 3;
    if (!Capture::GraphicsCaptureSession::IsSupported()) return 4;
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
    com_ptr<::IInspectable> inspectable;
    check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(), inspectable.put()));
    const auto factory = get_activation_factory<Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    Capture::GraphicsCaptureItem item{nullptr};
    check_hresult(factory->CreateForWindow(window, guid_of<Capture::GraphicsCaptureItem>(), put_abi(item)));
    auto pool = Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(inspectable.as<IDirect3DDevice>(),
        winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, item.Size());
    auto session = pool.CreateCaptureSession(item);
    session.IsCursorCaptureEnabled(false);
    session.StartCapture();
    int frames = 0;
    using clock = std::chrono::steady_clock;
    auto end = clock::now() + std::chrono::milliseconds(series ? 18000 : 2600);
    while (clock::now() < end && frames < (series ? 80 : 4)) {
        Sleep(45);
        auto frame = pool.TryGetNextFrame();
        if (!frame) continue;
        if (!isTarget(window, argv[1], argv[2])) break;
        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture, copy;
        check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Width < 128 || desc.Height < 96) return 5;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        check_hresult(device->CreateTexture2D(&desc, nullptr, copy.put()));
        context->CopyResource(copy.get(), texture.get());
        measure(context.get(), copy.get(), desc.Width, desc.Height);
        frame.Close();
        ++frames;
        Sleep(105);
    }
    session.Close();
    pool.Close();
    return frames ? 0 : 6;
} catch (const hresult_error &e) {
    std::cerr << "Windows capture error 0x" << std::hex << unsigned(e.code().value) << std::endl;
    return 7;
}
