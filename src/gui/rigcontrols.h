// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "theme.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSpinBox>

namespace wpe::gui::rigcontrols {
inline QLabel *label(const QString &text,bool muted=false)
{
    auto *l=new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (muted) l->setObjectName("muted");
    return l;
}

inline QPushButton *command(const char *key,const QString &text,const QString &tip={})
{
    auto *b=button(text,key,tip);
    b->setAutoDefault(false);
    return b;
}

inline QComboBox *choice(const QString &key)
{
    auto *c=new QComboBox;
    c->setObjectName(key);
    c->setMinimumContentsLength(4);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    return c;
}

inline QDoubleSpinBox *decimal(const QString &key,double low=-1000000,double high=1000000,
                        double step=1,int decimals=3)
{
    auto *s=new QDoubleSpinBox;
    s->setObjectName(key);
    s->setKeyboardTracking(false);
    s->setDecimals(decimals);
    s->setRange(low,high);
    s->setSingleStep(step);
    s->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    s->setMinimumWidth(86);
    return s;
}

inline QSpinBox *integer(const QString &key,int last)
{
    auto *s=new QSpinBox;
    s->setObjectName(key);
    s->setKeyboardTracking(false);
    s->setRange(0,last);
    return s;
}

} // namespace wpe::gui::rigcontrols
