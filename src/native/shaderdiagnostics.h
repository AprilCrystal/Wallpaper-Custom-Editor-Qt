// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QElapsedTimer>
#include <QJsonValue>
#include <QSet>
#include <QString>

namespace wpe {
// Best effort. Consume only new lines mentioning the exact custom shader
// family of this snapshot. Never echo host paths or unrelated log text.
class ShaderDiagnostics {
public:
    void arm(const QJsonValue &scene,const QString &log);
    QString error();
private:
    QElapsedTimer age;
    QString path,issue;
    QSet<QString> shaders;
    qint64 offset=0,read=0,checked=-1;
    QByteArray pending;
};
} // namespace wpe
