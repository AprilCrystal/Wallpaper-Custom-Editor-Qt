// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;

namespace wpe::gui {
struct RecoveryHost {
    using Reply=std::function<void(const QJsonObject &,const QString &)>;
    std::function<void(QString type,QString operation,QString key,int seconds,Reply)> submit;
    std::function<void(QString type,QString key,QString title)> restore;
    std::function<void(QString type,QString path,QString project)> open;
    QString initialType="scene";
    bool canSave=false;
    int interval=120;
};
void showRecoveryDialog(QWidget *parent,RecoveryHost host);
} // namespace wpe::gui
