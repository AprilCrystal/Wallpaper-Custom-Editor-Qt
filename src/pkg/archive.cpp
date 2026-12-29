// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "archive.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QtEndian>
#include <limits>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace wpe::pkg {
namespace {
constexpr int MaxEntries = 100000;
constexpr int MaxPathBytes = 4096;
constexpr qint64 MaxIndexBytes = 16 * 1024 * 1024;
constexpr qint64 MaxPayload = std::numeric_limits<quint32>::max();
constexpr qint64 Chunk = 1024 * 1024;

void check(bool ok, const QString &message)
{
    if (!ok)
        throw Error(message);
}

void checkVersion(const QString &version)
{
    static const QRegularExpression pattern(QStringLiteral(R"(\APKGV[0-9]{4}\z)"));
    check(pattern.match(version).hasMatch(), "Invalid PKG version");
}

void checkComponent(const QString &name)
{
    static const QRegularExpression unsafe(QStringLiteral(R"rx([<>:"/\\|?*\x00-\x1f]|[. ]\z)rx"));
    static const QRegularExpression device(
        QStringLiteral(R"(\A(?:con|prn|aux|nul|clock\$|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(\.|\z))"),
        QRegularExpression::CaseInsensitiveOption);
    check(!name.isEmpty() && name.size() <= 255 && !unsafe.match(name).hasMatch()
              && !device.match(name).hasMatch(), "Unsafe path component: " + name);
}

// A path must represent the same thing on a case-insensitive Windows volume.
// Store a trailing slash only in the value so files cannot alias directories.
class PathTable {
public:
    void add(const QString &path)
    {
        const auto bytes = path.toUtf8();
        check(bytes.size() <= MaxPathBytes && QString::fromUtf8(bytes) == path,
              "Invalid UTF-8 path or path too long");
        m_indexBytes += 12 + bytes.size();
        check(m_indexBytes <= MaxIndexBytes, "PKG index too large");
        const auto parts = path.split('/');
        check(parts.size() <= 64, "Path nesting too deep");
        QString prefix;
        for (qsizetype i = 0; i < parts.size(); ++i) {
            checkComponent(parts[i]);
            prefix += parts[i];
            const auto key = prefix.normalized(QString::NormalizationForm_C).toCaseFolded();
            const bool directory = i + 1 < parts.size();
            if (directory)
                prefix += '/';
            const auto it = m_paths.constFind(key);
            if (it == m_paths.cend())
                m_paths.insert(key, prefix);
            else
                check(directory && it.value() == prefix, "Path collision: " + path);
        }
    }

private:
    qint64 m_indexBytes = 16;
    QHash<QString, QString> m_paths;
};

quint32 read32(QFile &file)
{
    uchar data[4];
    check(file.read(reinterpret_cast<char *>(data), 4) == 4, "Truncated PKG index");
    return qFromLittleEndian<quint32>(data);
}

QString readString(QFile &file, quint32 limit)
{
    const auto n = read32(file);
    check(n > 0 && n <= limit, "Invalid PKG string length");
    const auto bytes = file.read(n);
    const QString result = QString::fromUtf8(bytes);
    check(bytes.size() == n && result.toUtf8() == bytes, "Truncated or invalid UTF-8 string");
    return result;
}

bool linked(const QFileInfo &info)
{
#ifdef Q_OS_WIN
    const QString name = QDir::toNativeSeparators(info.absoluteFilePath());
    const auto attr = GetFileAttributesW(reinterpret_cast<LPCWSTR>(name.utf16()));
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT))
        return true; // Includes directory junctions.
#endif
    return info.isSymLink() || info.isJunction();
}

void checkDirectory(QString path)
{
    for (;;) {
        const QFileInfo info(path);
        check(info.isDir() && !linked(info), "Missing or linked directory: " + path);
        if (info.isRoot())
            return;
        const QString parent = info.absolutePath();
        check(parent != path, "Invalid parent: " + path);
        path = parent;
    }
}

QString newDestination(const QString &path)
{
    const QFileInfo info(path);
    checkComponent(info.fileName());
    checkDirectory(info.absolutePath());
    check(!linked(info) && !info.exists(), "Destination already exists: " + path);
    return info.absoluteFilePath();
}

template<class Writer>
void publishFile(const QString &path, Writer write)
{
    const QString dest = newDestination(path);
    QTemporaryFile temp(QFileInfo(dest).absolutePath() + "/.wpe-XXXXXX");
    if (!temp.open())
        throw Error(temp.errorString());
    write(temp);
    if (!temp.flush() || !temp.rename(dest))
        throw Error("Cannot publish " + dest + ": " + temp.errorString());
    temp.setAutoRemove(false);
}

void writeBytes(QIODevice &out, const char *bytes, qint64 length)
{
    if (out.write(bytes, length) != length)
        throw Error("Short write: " + out.errorString());
}

void transfer(QFile &input, QIODevice &output, qint64 length)
{
    QByteArray buffer(qMin(Chunk, length), Qt::Uninitialized);
    while (length > 0) {
        const auto n = input.read(buffer.data(), qMin(Chunk, length));
        if (n <= 0)
            throw Error("Short read: " + input.fileName());
        writeBytes(output, buffer.constData(), n);
        length -= n;
    }
}
} // namespace

Archive::Archive(const QString &fileName) : m_file(fileName)
{
    if (!m_file.open(QIODevice::ReadOnly))
        throw Error(fileName + ": " + m_file.errorString());
    m_version = readString(m_file, 8);
    checkVersion(m_version);
    const auto count = read32(m_file);
    const auto length = m_file.size();
    check(count > 0 && count <= MaxEntries && 16 + 13LL * count <= length,
          "Invalid PKG entry count");
    PathTable table;
    qint64 next = 0;
    for (quint32 i = 0; i < count; ++i) {
        const auto path = readString(m_file, MaxPathBytes);
        table.add(path);
        const auto offset = read32(m_file);
        const auto size = read32(m_file);
        check(offset == next && next + size <= MaxPayload, "Invalid PKG range: " + path);
        m_entries.append(Entry{path, offset, size});
        next += size;
    }
    m_dataStart = m_file.pos();
    check(m_dataStart + next == length, "Payload does not match PKG index");
}

void Archive::copy(const Entry &entry, QIODevice &destination)
{
    check(m_file.seek(m_dataStart + entry.offset), "Cannot seek to: " + entry.path);
    transfer(m_file, destination, entry.size);
}

void Archive::copyEntry(const QString &path, QIODevice &destination)
{
    for (const auto &entry : std::as_const(m_entries)) {
        if (entry.path == path)
            return copy(entry, destination);
    }
    throw Error("Entry not found: " + path);
}

void Archive::extract(const QString &path, const QString &newFile)
{
    publishFile(newFile, [&](QIODevice &out) { copyEntry(path, out); });
}
} // namespace wpe::pkg
