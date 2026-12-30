// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QMap>
#include <QJsonObject>
#include <QJsonArray>

namespace wpe::scene::script {
// Offsets refer to the original UTF-16 source. Never patch the saved script.
struct Callback {
    struct Exit { int line, start, end, expressionStart, expressionEnd; };
    QString name;
    int line = 0, bodyStart = 0, bodyEnd = 0, endLine = 0;
    QMap<int,int> statements;
    QList<Exit> exits;
    QStringList variables,parameters;
    QJsonObject describe() const;
};

QList<Callback> callbacks(const QString &source);
QJsonObject watchpoints(const QString &source);
QJsonObject watchBaseline(const QJsonObject &property,const QJsonObject &controls,const QString &expression);
} // namespace wpe::scene::script
