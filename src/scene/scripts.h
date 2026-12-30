// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <optional>

namespace wpe::scene::script {
constexpr int MaxUnits=262144;

// All offsets count UTF-16 code units from zero, matching QTextCursor.
// Human-facing lines and columns start at one.
QJsonObject check(const QString &source,bool includeTokens=false);
QJsonObject find(const QString &source,const QString &query,Qt::CaseSensitivity sensitivity,
                 bool wholeWord,const QJsonValue &replacement=QJsonValue::Undefined);
QJsonArray targets(const QJsonObject &layer,bool attachedOnly=false);
QJsonObject describe(const QJsonObject &layer,const QString &path);
QJsonObject list(const QJsonObject &scene,std::optional<qint64> id={});
QJsonObject applyInputs(QJsonObject original,const QJsonObject &changes);
QString fingerprint(const QString &source);
QJsonArray templates(const QString &installation={});

class Symbols {
public:
    // Root is the explicitly chosen installation directory, not a workshop path.
    explicit Symbols(const QString &installation={});
    QJsonObject complete(const QString &prefix,const QJsonObject &inputs={},
                         const QJsonArray &declarations={}) const;
    bool installed() const { return !globals.isEmpty(); }
private:
    QMap<QString,QString> globals;
    QMap<QString,QStringList> bases;
    QMap<QString,QMap<QString,QString>> members;
    QString version;
};
} // namespace wpe::scene::script
