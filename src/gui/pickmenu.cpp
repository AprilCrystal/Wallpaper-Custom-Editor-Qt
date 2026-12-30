// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "pickmenu.h"
#include <QMenu>
#include <QRegularExpression>

namespace wpe::gui {
void showPickMenu(QWidget *owner,QPoint global,const Layout &layout,const HitList &hits,
                  scene::ObjectId current,std::function<void(LivePick)> chosen)
{
    auto *menu=new QMenu(owner);
    menu->setObjectName("pickList");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (owner->window()->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        menu->setAttribute(Qt::WA_DontShowOnScreen);
    menu->setAccessibleName(QObject::tr("选择指针下的图层"));
    if (hits.candidates.isEmpty())
        menu->addAction(QObject::tr("此处没有可选图层"))->setEnabled(false);
    const auto metrics=menu->fontMetrics();
    // Keep very deep stacks navigable on a small screen, including by keyboard.
    QMenu *page=menu;
    QMenu *pages=nullptr;
    int i=0;
    for (const auto &hit : hits.candidates) {
        if (i && i%14==0) {
            if (!pages) {
                pages=menu->addMenu(QObject::tr("更多图层（%1）").arg(hits.candidates.size()-i));
                if (menu->testAttribute(Qt::WA_DontShowOnScreen)) pages->setAttribute(Qt::WA_DontShowOnScreen);
            }
            if (i>=210) {
                pages->addAction(QObject::tr("其余 %1 层可从图层树选择").arg(hits.candidates.size()-i))->setEnabled(false);
                break;
            }
            auto *next=pages->addMenu(QObject::tr("第 %1 至 %2 层").arg(i+1).arg(qMin(i+14,int(hits.candidates.size()))));
            if (menu->testAttribute(Qt::WA_DontShowOnScreen)) next->setAttribute(Qt::WA_DontShowOnScreen);
            page=next;
        }
        ++i;
        const auto &layer=layout.at(*hit.id);
        QString name=layer.object.value("name").toString().simplified();
        name.remove(QRegularExpression(QStringLiteral("[\\x{202A}-\\x{202E}\\x{2066}-\\x{2069}]")));
        if (name.isEmpty()) name=QObject::tr("图层");
        name=metrics.elidedText(name,Qt::ElideRight,210).replace('&',"&&");
        QString basis;
        if (hit.matched) basis=QObject::tr("原生帧匹配");
        else if (hit.boundsOnly) basis=hit.projected ? QObject::tr("投影范围") : QObject::tr("仅边界");
        else if (hit.projected) basis=QObject::tr("工程投影");
        else basis=layer.moving ? QObject::tr("脚本初值") : QObject::tr("文档位置");
        auto *row=page->addAction(QStringLiteral("#%1   %2\t%3").arg(*hit.id).arg(name,basis));
        row->setData(*hit.id);
        row->setCheckable(true);
        row->setChecked(hit.id==current);
        QObject::connect(row,&QAction::triggered,menu,[chosen,hit]{chosen(hit);});
    }
    if (hits.limited) {
        menu->addSeparator();
        menu->addAction(QObject::tr("部分图层仅检查了文档位置"))->setEnabled(false);
    }
    menu->popup(global);
}
} // namespace wpe::gui
