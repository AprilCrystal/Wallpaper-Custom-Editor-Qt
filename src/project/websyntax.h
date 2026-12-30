// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QString>

namespace wpe::project::web {
struct Reference {
    QString kind,value;
    int line=1,column=1,start=0;
    bool runtime=false,documentRelative=false;
};
struct Inspection {
    QList<Reference> references;
    QJsonArray tokens,diagnostics;
    bool incomplete=false;
};
Inspection inspect(const QString &language,const QString &text,bool tokens);
} // namespace wpe::project::web
