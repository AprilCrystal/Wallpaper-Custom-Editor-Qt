// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>
#include <QWidget>
#include <functional>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QTimer;
class QLineEdit;
namespace wpe::project { class Wallpaper; }

namespace wpe::gui {
class ScriptText;

class WebPane final : public QWidget {
public:
    using Command=std::function<void(project::Wallpaper &)>;
    struct Location {
        QString path;
        int start=0,position=0;
    };
    struct Index {
        qint64 revision=-1;
        QJsonObject files,report;
    };
    struct Page {
        Index index;
        QJsonObject file,text;
        int position=0;
    };

    explicit WebPane(bool dark);
    static Page read(const project::Wallpaper &doc,Index &cache,Location location,qint64 revision);
    void display(const Page &page);
    Location requested() const;
    void failed();
    void updateAccess(bool enabled);
    bool pending() const;
    void syntaxResult(quint64 id,const QJsonObject &result);
    std::function<void()> changed;
    std::function<void(Command)> run;
    std::function<void(quint64,const QString &,const QString &)> analyze;

    void addFile(const QString &path,const QString &input={});
    void replaceFile(const QString &input);
    void removeFile();
    void openFile(const QString &path,int position=0);

protected:
    bool eventFilter(QObject *object,QEvent *event) override;
private:
    void move(Location destination,Command cmd={});
    void fillTree();
    void fillReport();
    void updateEditor();
    void updateSummary();
    void showLocation();
    void chooseFile(bool fromDisk);
    void findText(bool backwards);

    QTreeWidget *files,*links;
    QLabel *fileName,*summary,*position,*diagnosis;
    QPushButton *apply,*restore,*more,*add,*previous,*next,*go;
    QAction *replace,*remove,*entry;
    ScriptText *code;
    QTimer *delay;
    QLineEdit *search;
    QTreeWidgetItem *selected=nullptr;
    Page current;
    Location target;
    bool navigating=false,sync=false,editable=false,allowed=false,hasDraft=false;
    quint64 generation=0;
};
} // namespace wpe::gui
