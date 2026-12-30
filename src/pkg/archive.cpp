// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "archive.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtEndian>
#include <algorithm>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <io.h>
#elif defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

namespace wpe::pkg {
namespace {
constexpr int MaxEntries = 100000;
constexpr int MaxPathBytes = 4096;
constexpr qint64 MaxIndexBytes = 16 * 1024 * 1024;
constexpr qint64 MaxPayload = std::numeric_limits<quint32>::max();
constexpr qint64 Chunk = 1024 * 1024;
const QString Manifest = QStringLiteral("wpe-package.json");
const QString Format = QStringLiteral("wpe-pkg-1");
const QString LooseFormat = QStringLiteral("wpe-scene-1");

void check(bool ok, const QString &message)
{
    if (!ok)
        throw Error(message);
}

// Identity is taken from the open file, not from a later path lookup. The
// recovery writer reopens each file on its own thread and checks both ends
// of the copy. Never seek a QFile that belongs to the renderer.
QByteArray stamp(QFile &f)
{
    QByteArray bytes;
    const auto append=[&](quint64 value) { bytes+=QByteArray::number(value)+':'; };
#ifdef Q_OS_WIN
    BY_HANDLE_FILE_INFORMATION info{};
    const auto handle=reinterpret_cast<HANDLE>(_get_osfhandle(f.handle()));
    check(GetFileInformationByHandle(handle,&info),"Cannot identify source file");
    append(info.dwVolumeSerialNumber);
    append(info.nFileIndexHigh);
    append(info.nFileIndexLow);
    append(info.ftLastWriteTime.dwHighDateTime);
    append(info.ftLastWriteTime.dwLowDateTime);
    append(info.nFileSizeHigh);
    append(info.nFileSizeLow);
#elif defined(Q_OS_UNIX)
    struct stat info{};
    check(fstat(f.handle(),&info)==0,"Cannot identify source file");
    append(info.st_dev);
    append(info.st_ino);
    append(info.st_size);
    append(info.st_mtime);
#else
    append(f.size());
    append(QFileInfo(f).lastModified().toMSecsSinceEpoch());
#endif
    return bytes;
}

void checkVersion(const QString &version)
{
    static const QRegularExpression pattern(QStringLiteral(R"(\APKGV[0-9]{4}\z)"));
    check(pattern.match(version).hasMatch(), "Invalid PKG version");
}

void checkProjectEntry(const QString &path)
{
    const auto first = path.section('/', 0, 0).normalized(QString::NormalizationForm_C).toCaseFolded();
    check(first != Manifest && first != "project.json" && first != "preview.png" && first != "scene.pkg",
          "Reserved project path: " + path);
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

void write32(QIODevice &out, quint32 number)
{
    const auto le = qToLittleEndian(number);
    writeBytes(out, reinterpret_cast<const char *>(&le), sizeof(le));
}

void writeString(QIODevice &out, const QString &text)
{
    const auto bytes = text.toUtf8();
    write32(out, quint32(bytes.size()));
    writeBytes(out, bytes.constData(), bytes.size());
}

void writeIndex(QIODevice &out, const QString &version, const QList<Entry> &entries)
{
    writeString(out, version);
    write32(out, quint32(entries.size()));
    qint64 offset = 0;
    for (const auto &entry : entries) {
        check(offset + entry.size <= MaxPayload, "PKG payload exceeds 32-bit limit");
        writeString(out, entry.path);
        write32(out, quint32(offset));
        write32(out, entry.size);
        offset += entry.size;
    }
}

void checkRegularFile(const QString &name)
{
    const QFileInfo info(name);
    check(info.isFile() && !linked(info), "Missing or linked file: " + name);
}

void openInput(QFile &file)
{
    checkRegularFile(file.fileName());
    if (!file.open(QIODevice::ReadOnly))
        throw Error(file.fileName() + ": " + file.errorString());
    // A hard link looks like a regular file to QFileInfo. Reject aliases to
    // other files when reading manifests and their untrusted asset lists.
#ifdef Q_OS_WIN
    BY_HANDLE_FILE_INFORMATION info{};
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(file.handle()));
    check(GetFileInformationByHandle(handle, &info) && info.nNumberOfLinks == 1,
          "Cannot verify unique workspace file: " + file.fileName());
#elif defined(Q_OS_UNIX)
    struct stat info{};
    check(fstat(file.handle(), &info) == 0 && info.st_nlink == 1,
          "Cannot verify unique workspace file: " + file.fileName());
#endif
}

template<class Writer>
void createFile(const QString &path, Writer write)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        throw Error(path + ": " + file.errorString());
    write(file);
    if (!file.flush())
        throw Error("Cannot flush " + path + ": " + file.errorString());
}

QJsonObject readManifest(const QDir &workspace)
{
    QFile file(workspace.filePath(Manifest));
    openInput(file);
    constexpr qint64 limit = 2 * MaxIndexBytes;
    check(file.size() > 0 && file.size() <= limit, "Invalid manifest size");
    const auto raw = file.read(limit + 1);
    check(raw.size() == file.size() && raw.size() <= limit && raw.isValidUtf8(),
          "Incomplete or invalid UTF-8 manifest");
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(raw, &error);
    check(doc.isObject(), "Bad manifest: " + error.errorString());
    const auto result = doc.object();
    const auto format = result.value("format").toString();
    check(format == Format || format == LooseFormat, "Unsupported workspace format");
    return result;
}

// Validate every component before accessing a workspace asset. Symlinks and
// Windows junctions may have been introduced since the original extraction.
QString assetPath(const QDir &files, const QString &path)
{
    QString result = files.absolutePath();
    const auto parts = path.split('/');
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        result += '/' + parts[i];
        const QFileInfo info(result);
        check(info.isDir() && !linked(info), "Missing or linked asset directory: " + result);
    }
    return result + '/' + parts.last();
}
} // namespace

void checkInputDirectory(const QString &path)
{
    check(!path.isEmpty(),"Missing directory");
    checkDirectory(QFileInfo(path).absoluteFilePath());
}

void checkInputFile(const QString &file)
{
    checkDirectory(QFileInfo(file).absolutePath());
    checkRegularFile(file);
}

void openAssetInput(QFile &file)
{
    checkDirectory(QFileInfo(file).absolutePath());
    openInput(file);
}

void writeNewFile(const QString &path, const QByteArray &data)
{
    publishFile(path, [&](QIODevice &out) { writeBytes(out, data.constData(), data.size()); });
}

Archive::Archive(const QString &fileName) : m_file(fileName)
{
    if (!m_file.open(QIODevice::ReadOnly))
        throw Error(fileName + ": " + m_file.errorString());
    m_sourceStamp=stamp(m_file);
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

Archive::Archive(const QString &version, const QByteArray &initialScene) : m_version(version)
{
    checkVersion(version);
    check(initialScene.size() <= MaxPayload, "Initial scene exceeds PKG limits");
    const QString name = QStringLiteral("scene.json");
    m_dataStart = 16 + 12 + name.size();
    m_entries.append(Entry{name, 0, quint32(initialScene.size())});
    m_memory.insert(name, initialScene);
}

Archive::Tail Archive::prepareAppend(const QMap<QString, QByteArray> &files, qint64 sceneBytes,
                                      const FilePayloads &streams)
{
    check(files.size()+streams.size() <= MaxEntries - m_entries.size(), "Too many PKG entries");
    check(sceneBytes >= 0 && sceneBytes <= MaxPayload, "Invalid scene length");
    Tail tail(*this);
    PathTable table;
    qint64 offset = 0, sceneDelta = 0;
    for (const auto &entry : std::as_const(m_entries)) {
        if (!files.isEmpty() || !streams.isEmpty()) table.add(entry.path);
        offset += entry.size;
        if (entry.path == "scene.json") sceneDelta = sceneBytes - entry.size;
    }
    // Both the live index (original scene) and the saved index (edited
    // scene) must fit in the format's 32-bit relative offsets.
    const qint64 limit = MaxPayload - qMax<qint64>(0, sceneDelta);
    check(offset <= limit, "PKG payload exceeds 32-bit limit");
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        table.add(it.key());
        checkProjectEntry(it.key());
        check(it.value().size() <= limit - offset, "Asset exceeds PKG payload limit: " + it.key());
        tail.entries.append(Entry{it.key(), quint32(offset), quint32(it.value().size())});
        offset += it.value().size();
    }
    for (auto it=streams.cbegin();it!=streams.cend();++it) {
        table.add(it.key());
        checkProjectEntry(it.key());
        const auto &blob=it.value();
        check(blob.file && blob.file->isOpen() && blob.length>0 && blob.file->size()==blob.length &&
              blob.length<=limit-offset && blob.size()<=limit-offset,"Invalid or oversized staged media");
        tail.entries.append(Entry{it.key(),quint32(offset),quint32(blob.size())});
        offset+=blob.size();
    }
    tail.streams=streams;
    tail.files = files;
    tail.before = m_assetVersion;
    tail.after = files.isEmpty() && streams.isEmpty() ? tail.before : ++m_serial;
    return tail;
}

void Archive::Tail::apply(bool forward) const
{
    check(owner.m_assetVersion == (forward ? before : after), "Out of order PKG append");
    if (forward) {
        owner.m_entries.append(entries);
        owner.m_memory.insert(files);
        owner.m_streams.insert(streams);
        owner.m_assetVersion = after;
    } else {
        for (auto it = entries.crbegin(); it != entries.crend(); ++it) {
            owner.m_entries.removeLast();
            owner.m_memory.remove(it->path);
            owner.m_streams.remove(it->path);
        }
        owner.m_assetVersion = before;
    }
}

Archive::Snapshot Archive::snapshot(qint64 sceneBytes) const
{
    struct Input { QString path; QByteArray id,prefix; };
    Snapshot result;
    Input source;
    if (m_file.isOpen()) source={QFileInfo(m_file).absoluteFilePath(),m_sourceStamp,{}};
    QMap<QString,Input> media;
    for (auto it=m_streams.cbegin();it!=m_streams.cend();++it) {
        auto &file=*it->file;
        check(file.isOpen() && file.flush() && file.size()==it->length,"Staged video changed");
        const auto path=file.fileName();
        media.insert(it.key(),{path,stamp(file),it->prefix});
        result.keepAlive.append(it->file);
    }
    qint64 payload=0,header=16;
    auto table=m_entries;
    bool found=false;
    for (auto &e : table) {
        header+=12+e.path.toUtf8().size();
        if (e.path=="scene.json") { e.size=0; found=true; }
        payload+=e.size;
    }
    check(found && sceneBytes>=0 && payload+sceneBytes<=MaxPayload && header<=MaxIndexBytes,
          "Recovery package exceeds format limits");
    result.bytes=header+payload;
    result.write=[table,version=m_version,start=m_dataStart,memory=m_memory,source,media](QIODevice &out) {
        writeIndex(out,version,table);
        QFile file(source.path);
        if (!source.path.isEmpty()) {
            openAssetInput(file);
            check(stamp(file)==source.id,"Source package changed. Reopen before backing up");
        }
        for (const auto &e : table) {
            if (e.path=="scene.json") continue;
            auto bytes=memory.constFind(e.path);
            if (bytes!=memory.cend()) {
                check(bytes->size()==e.size,"Invalid recovery asset size");
                writeBytes(out,bytes->constData(),bytes->size());
                continue;
            }
            auto item=media.constFind(e.path);
            if (item!=media.cend()) {
                QFile stream(item->path);
                openAssetInput(stream);
                check(stamp(stream)==item->id && stream.size()+item->prefix.size()==e.size,"Staged media changed");
                writeBytes(out,item->prefix.constData(),item->prefix.size());
                transfer(stream,out,stream.size());
                check(stamp(stream)==item->id,"Staged media changed during backup");
                continue;
            }
            check(file.seek(start+e.offset),"Cannot seek recovery input");
            transfer(file,out,e.size);
        }
        if (file.isOpen()) check(stamp(file)==source.id,"Source package changed during backup");
    };
    return result;
}

void Archive::restoreSnapshot(const QString &source,qint64 bytes,const QByteArray &sha256,
                              const QByteArray &scene,const QString &target)
{
    QFile checked(source);
    openAssetInput(checked);
    check(checked.size()==bytes && sha256.size()==32,"Unexpected recovery asset size");
    const auto original=stamp(checked);
    QCryptographicHash digest(QCryptographicHash::Sha256);
    check(digest.addData(&checked) && digest.result()==sha256,"Recovery asset checksum mismatch");
    Archive assets(source);
    check(original==assets.m_sourceStamp,"Recovery resources changed while opening");
    check(assets.readEntry("scene.json",0).isEmpty(),"Invalid recovery package");
    assets.saveWithEntry("scene.json",scene,target);
    check(stamp(assets.m_file)==original,"Recovery resources changed while reading");
}

void Archive::copy(const Entry &entry, QIODevice &destination)
{
    const auto it = m_memory.constFind(entry.path);
    if (it != m_memory.cend()) {
        writeBytes(destination, it.value().constData(), it.value().size());
        return;
    }
    const auto stream=m_streams.constFind(entry.path);
    if (stream!=m_streams.cend()) {
        check(stream->file->size()==stream->length && stream->file->seek(0),"Staged video size changed");
        writeBytes(destination,stream->prefix.constData(),stream->prefix.size());
        transfer(*stream->file,destination,stream->length);
        return;
    }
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

QByteArray Archive::readEntry(const QString &path, qint64 limit)
{
    for (const auto &entry : std::as_const(m_entries)) {
        if (entry.path != path)
            continue;
        check(entry.size <= limit, "Entry too large: " + path);
        const auto it = m_memory.constFind(path);
        if (it != m_memory.cend()) return it.value();
        QBuffer result;
        result.open(QIODevice::WriteOnly);
        copy(entry, result);
        return result.data();
    }
    throw Error("Entry not found: " + path);
}

QString Archive::stagedMedia(const QString &entry,qint64 offset,qint64 length) const
{
    const auto it=m_streams.constFind(entry);
    if (it==m_streams.cend() || offset!=it->prefix.size() || length!=it->length) return {};
    check(it->file->size()==it->length,"Staged video size changed");
    return it->file->fileName();
}

QByteArray Archive::readRange(const QString &path, qint64 start, qint64 length)
{
    for (const auto &entry : std::as_const(m_entries)) {
        if (entry.path != path)
            continue;
        check(start >= 0 && start <= entry.size && length >= 0 && length <= entry.size - start,
              "Read outside entry: " + path);
        const auto it = m_memory.constFind(path);
        if (it != m_memory.cend()) return it.value().mid(start, length);
        const auto stream=m_streams.constFind(path);
        if (stream!=m_streams.cend()) {
            QByteArray bytes;
            const qint64 n=stream->prefix.size();
            if (start<n) bytes=stream->prefix.mid(start,length);
            if (bytes.size()==length) return bytes;
            check(stream->file->size()==stream->length && stream->file->seek(qMax<qint64>(0,start-n)),
                  "Staged video unavailable");
            bytes+=stream->file->read(length-bytes.size());
            check(bytes.size()==length,"Short staged video read");
            return bytes;
        }
        check(m_file.seek(m_dataStart + entry.offset + start), "Cannot seek to: " + path);
        const auto bytes = m_file.read(length);
        check(bytes.size() == length, "Short read: " + path);
        return bytes;
    }
    throw Error("Entry not found: " + path);
}

void Archive::saveWithEntry(const QString &path, const QByteArray &content, const QString &newFile)
{
    check(content.size() <= MaxPayload, "Replacement too large");
    auto output = m_entries;
    auto it = std::find_if(output.begin(), output.end(), [&](const Entry &e) { return e.path == path; });
    check(it != output.end(), "Entry not found: " + path);
    it->size = quint32(content.size());
    publishFile(newFile, [&](QIODevice &out) {
        writeIndex(out, m_version, output);
        for (const auto &entry : std::as_const(m_entries)) {
            if (entry.path == path)
                writeBytes(out, content.constData(), content.size());
            else
                copy(entry, out);
        }
    });
}

void Archive::extract(const QString &path, const QString &newFile)
{
    publishFile(newFile, [&](QIODevice &out) { copyEntry(path, out); });
}

void Archive::unpack(const QString &newDirectory)
{
    const QString dest = newDestination(newDirectory);
    QTemporaryDir staging(QFileInfo(dest).absolutePath() + "/.wpe-unpack-XXXXXX");
    check(staging.isValid(), "Cannot create temporary workspace: " + staging.errorString());
    writeWorkspace(staging.path(), nullptr);
    check(QDir().rename(staging.path(), dest), "Cannot publish workspace: " + dest);
    staging.setAutoRemove(false);
}

void Archive::writeWorkspace(const QString &directory, const QByteArray *looseScene)
{
    const QDir root(directory);
    const QDir files(looseScene ? directory : root.filePath("files"));
    QJsonArray paths;
    for (const auto &entry : std::as_const(m_entries)) {
        const auto path = files.filePath(entry.path);
        const auto parent = QFileInfo(path).absolutePath();
        check(QDir().mkpath(parent), "Cannot create asset directory: " + parent);
        checkDirectory(parent);
        createFile(path, [&](QFile &file) {
            if (looseScene && entry.path == "scene.json")
                writeBytes(file, looseScene->constData(), looseScene->size());
            else
                copy(entry, file);
        });
        paths.append(entry.path);
    }
    const QJsonObject manifest{{"format", looseScene ? LooseFormat : Format}, {"version", m_version}, {"entries", paths}};
    const auto bytes = QJsonDocument(manifest).toJson();
    createFile(root.filePath(Manifest), [&](QFile &file) {
        writeBytes(file, bytes.constData(), bytes.size());
    });
}

void checkRelativePaths(const QStringList &paths)
{
    PathTable names;
    for (const auto &path : paths) names.add(path);
}

void writeNewStream(const QString &path,const std::function<void(QIODevice &)> &write)
{
    publishFile(path,write);
}

void publishDirectory(const QString &newDirectory,const QString &inputDirectory,
                      const std::function<void(const QDir &)> &populate)
{
    const QString dest = newDestination(newDirectory);
    const auto parent = QFileInfo(dest).absoluteDir().canonicalPath();
    check(!parent.isEmpty(), "Missing project parent");
    if (!inputDirectory.isEmpty()) {
        const auto relative = QDir(inputDirectory).relativeFilePath(parent);
        check(QDir::isAbsolutePath(relative) || relative == ".." || relative.startsWith("../"),
              "Cannot export inside the input project or workspace");
    }
    QTemporaryDir staging(parent + "/.wpe-project-XXXXXX");
    check(staging.isValid(), "Cannot create temporary project: " + staging.errorString());
    populate(QDir(staging.path()));
    check(QDir().rename(staging.path(), dest), "Cannot publish project: " + dest);
    staging.setAutoRemove(false);
}

void Archive::publishProject(const QString &newDirectory, const QString &inputDirectory, bool packed,
                             const QByteArray &project, const QByteArray &scene, const QByteArray &previewPng)
{
    bool hasScene = false;
    qint64 total = scene.size();
    for (const auto &entry : std::as_const(m_entries)) {
        checkProjectEntry(entry.path);
        if (entry.path == "scene.json") hasScene = true;
        else total += entry.size;
    }
    check(hasScene && total <= MaxPayload, "Missing scene.json or project exceeds PKG limits");
    publishDirectory(newDirectory,inputDirectory,[&](const QDir &staging) {
        writeNewFile(staging.filePath("project.json"), project);
        if (!previewPng.isEmpty()) writeNewFile(staging.filePath("preview.png"), previewPng);
        if (packed)
            saveWithEntry("scene.json", scene, staging.filePath("scene.pkg"));
        else
            writeWorkspace(staging.path(), &scene);
    });
}

void pack(const QString &workspace, const QString &newFile)
{
    check(!workspace.isEmpty(), "Workspace path is empty");
    const QDir root(QDir(workspace).absolutePath());
    checkDirectory(root.absolutePath());
    const auto manifest = readManifest(root);
    const bool loose = manifest.value("format").toString() == LooseFormat;
    const QDir files(loose ? root.absolutePath() : root.filePath("files"));
    if (loose) checkRegularFile(root.filePath("project.json"));
    else checkDirectory(files.absolutePath());
    const auto version = manifest.value("version").toString();
    checkVersion(version);
    const auto paths = manifest.value("entries").toArray();
    check(!paths.isEmpty() && paths.size() <= MaxEntries, "Invalid manifest entry count");
    check(!loose || paths.contains("scene.json"), "Loose project requires scene.json");
    PathTable table;
    QList<Entry> entries;
    qint64 next = 0;
    for (const auto &value : paths) {
        const auto path = value.toString();
        table.add(path);
        if (loose) checkProjectEntry(path);
        const auto asset = assetPath(files, path);
        checkRegularFile(asset);
        const qint64 size = QFileInfo(asset).size();
        check(size >= 0 && size <= MaxPayload - next, "PKG payload exceeds 32-bit limit: " + path);
        entries.append(Entry{path, quint32(next), quint32(size)});
        next += size;
    }
    publishFile(newFile, [&](QIODevice &out) {
        writeIndex(out, version, entries);
        for (const auto &entry : std::as_const(entries)) {
            QFile input(assetPath(files, entry.path));
            openInput(input);
            transfer(input, out, entry.size);
            check(input.size() == entry.size, "Asset size changed while packing: " + entry.path);
        }
    });
}
} // namespace wpe::pkg
