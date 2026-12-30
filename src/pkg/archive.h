// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QDir>
#include <QFile>
#include <QTemporaryFile>
#include <memory>
#include <functional>
#include <QList>
#include <QMap>
#include <QString>
#include <stdexcept>

namespace wpe::pkg {

class Error : public std::runtime_error {
public:
    explicit Error(const QString &message) : std::runtime_error(message.toUtf8().constData()) {}
};

struct Entry {
    QString path;
    quint32 offset; // Relative to the first byte following the complete index.
    quint32 size;
};

// Imported videos keep a small TEX header and a private, seekable copy of
// the original media. Undo and redo share this immutable payload.
struct FilePayload {
    QByteArray prefix;
    std::shared_ptr<QTemporaryFile> file;
    qint64 length=0;
    qint64 size() const { return prefix.size()+length; }
};
using FilePayloads=QMap<QString,FilePayload>;

// A validated index and one read-only handle. Payloads are streamed on demand.
// All operations report invalid inputs and I/O failures by throwing Error.
class Archive {
public:
    explicit Archive(const QString &fileName);
    Archive(const QString &version, const QByteArray &initialScene);
    const QString &version() const { return m_version; }
    const QList<Entry> &entries() const { return m_entries; }
    qint64 dataStart() const { return m_dataStart; }

    // Recovery keeps the writer's I/O independent from the live archive.
    // The owner holds keepAlive on its thread while write runs on a worker.
    // The resource index retains the scene slot, with a zero-length payload.
    struct Snapshot {
        qint64 bytes=0;
        QList<std::shared_ptr<QTemporaryFile>> keepAlive;
        std::function<void(QIODevice &)> write;
    };
    Snapshot snapshot(qint64 sceneBytes) const;
    static void restoreSnapshot(const QString &source,qint64 bytes,const QByteArray &sha256,
                                const QByteArray &scene,const QString &target);

    // A structural command owns its validated tail, including while undone.
    // The original archive handle and its offsets never change.
    class Tail {
    public:
        void apply(bool forward) const;
    private:
        friend class Archive;
        explicit Tail(Archive &owner) : owner(owner) {}
        Archive &owner;
        QList<Entry> entries;
        QMap<QString, QByteArray> files;
        FilePayloads streams;
        quint64 before = 0, after = 0;
    };
    Tail prepareAppend(const QMap<QString, QByteArray> &files, qint64 sceneBytes,
                       const FilePayloads &streams = {});
    QString stagedMedia(const QString &entry,qint64 offset,qint64 length) const;
    quint64 assetVersion() const { return m_assetVersion; }

    void copyEntry(const QString &path, QIODevice &destination);
    QByteArray readEntry(const QString &path, qint64 limit);
    QByteArray readRange(const QString &path, qint64 start, qint64 length);
    // Save one edited entry to a new archive; stream every other entry verbatim.
    void saveWithEntry(const QString &path, const QByteArray &content, const QString &newFile);
    void extract(const QString &path, const QString &newFile);
    // Creates newDirectory/{wpe-package.json,files/} as one publication.
    void unpack(const QString &newDirectory);
    // Stage and publish a complete project. The scene replaces the indexed
    // scene.json, every other entry is streamed unchanged.
    void publishProject(const QString &newDirectory, const QString &inputDirectory, bool packed,
                        const QByteArray &project, const QByteArray &scene, const QByteArray &previewPng);

private:
    void copy(const Entry &entry, QIODevice &destination);
    void writeWorkspace(const QString &directory, const QByteArray *looseScene);
    QFile m_file;
    QByteArray m_sourceStamp;
    QString m_version;
    QList<Entry> m_entries;
    QMap<QString, QByteArray> m_memory;
    FilePayloads m_streams;
    quint64 m_assetVersion = 0, m_serial = 0;
    qint64 m_dataStart = 0;
};

// The format fixes the base directory to files/ (workspace) or . (loose
// project). The manifest supplies version and order, never a caller-defined root.
void pack(const QString &workspace, const QString &newFile);
void checkInputDirectory(const QString &path);
void checkInputFile(const QString &file);
void openAssetInput(QFile &file);
void writeNewFile(const QString &path, const QByteArray &data);
void writeNewStream(const QString &path,const std::function<void(QIODevice &)> &write);
// Use the same Windows path, link and collision rules for loose wallpapers
// and the files in a packaged Scene.
void checkRelativePaths(const QStringList &paths);
void publishDirectory(const QString &newDirectory,const QString &inputDirectory,
                      const std::function<void(const QDir &)> &populate);

} // namespace wpe::pkg
