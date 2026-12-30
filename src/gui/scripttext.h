// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QPlainTextEdit>
#include "scene/scripts.h"

class QCompleter;
class QStringListModel;

namespace wpe::gui {
class SourceColors;
class ScriptText final : public QPlainTextEdit {
public:
    explicit ScriptText(bool dark,QWidget *parent=nullptr);
    QString source() const;
    void analyze(const QJsonObject &result);
    void locate(int offset,int length=0);
    void suggest();
    scene::script::Symbols api;
    QJsonObject inputs,controls;
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
private:
    void margins();
    void selection();
    void drawGutter();
    void indent(bool back);
    QWidget *numbers;
    SourceColors *colors;
    QCompleter *completion;
    QStringListModel *model;
    QMap<QString,QString> details;
    QJsonArray declarations,issues;
    QColor currentLine,muted,problem;
};
} // namespace wpe::gui
