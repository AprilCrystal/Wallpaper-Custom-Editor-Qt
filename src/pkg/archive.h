// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QFile>
#include <QList>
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

// A validated index and one read-only handle. Payloads are streamed on demand.
// All operations report invalid inputs and I/O failures by throwing Error.
class Archive {
public:
    explicit Archive(const QString &fileName);
    const QString &version() const { return m_version; }
    const QList<Entry> &entries() const { return m_entries; }
    qint64 dataStart() const { return m_dataStart; }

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
    QString m_version;
    QList<Entry> m_entries;
    qint64 m_dataStart = 0;
};

// The format fixes the base directory to files/ (workspace) or . (loose
// project). The manifest supplies version and order, never a caller-defined root.
void pack(const QString &workspace, const QString &newFile);
void checkInputFile(const QString &file);
void writeNewFile(const QString &path, const QByteArray &data);

} // namespace wpe::pkg
