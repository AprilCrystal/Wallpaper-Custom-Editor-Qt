// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "properties.h"
#include "pkg/archive.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>

namespace wpe::scene {
namespace {
using pkg::Error;
using namespace Qt::StringLiterals;

bool truth(const QJsonValue &v)
{
    if (v.isDouble()) return v.toDouble()!=0;
    return v.isBool() ? v.toBool() : !v.toString().isEmpty();
}

double number(const QJsonValue &v,bool &valid)
{
    valid=true;
    if (v.isDouble()) return v.toDouble();
    if (v.isBool()) return v.toBool() ? 1 : 0;
    const auto s=v.toString().trimmed();
    if (s.isEmpty()) return 0;
    const auto n=s.toDouble(&valid);
    valid=valid && std::isfinite(n);
    return n;
}

// A bounded expression reader for display conditions only. There is no object
// lookup other than a known property followed by .value. No JS is evaluated.
class Condition {
public:
    Condition(const QString &source,const QJsonObject &properties) : text(source),controls(properties) {}
    QJsonObject run()
    {
        bool show=true;
        QString state="always",message;
        try {
            if (text.size()>2048) fail("Condition exceeds 2048 characters");
            spaces();
            if (pos<text.size()) {
                show=truth(expression(0));
                spaces();
                if (pos!=text.size()) fail("Unexpected token");
                state=show ? "shown" : "hidden";
            }
        } catch (const Error &e) {
            message=QString::fromUtf8(e.what());
            state=missing ? "unbound" : "invalid";
            // An invalid display condition must not hide a user's property.
            show=true;
        }
        QJsonObject result{{"state",state},{"visible",show},{"references",keys}};
        if (!message.isEmpty()) {
            result.insert("error",message);
            result.insert("column",pos+1);
        }
        return result;
    }
private:
    const QString &text;
    const QJsonObject &controls;
    qsizetype pos=0;
    int nodes=0;
    bool missing=false;
    QJsonArray keys;

    [[noreturn]] void fail(const QString &reason) const { throw Error(reason); }
    void spaces() { while (pos<text.size() && text.at(pos).isSpace()) ++pos; }
    bool eat(QLatin1StringView op)
    {
        spaces();
        if (!QStringView(text).sliced(pos).startsWith(op)) return false;
        pos+=op.size();
        return true;
    }
    QJsonValue expression(int depth)
    {
        auto v=conjunction(depth);
        while (eat("||"_L1)) {
            const auto b=conjunction(depth);
            v=truth(v) || truth(b);
        }
        return v;
    }
    QJsonValue conjunction(int depth)
    {
        auto v=comparison(depth);
        while (eat("&&"_L1)) {
            const auto b=comparison(depth);
            v=truth(v) && truth(b);
        }
        return v;
    }
    QJsonValue comparison(int depth)
    {
        const auto a=atom(depth);
        for (auto op : {"==="_L1,"!=="_L1,"=="_L1,"!="_L1,">="_L1,"<="_L1,">"_L1,"<"_L1}) {
            if (!eat(op)) continue;
            const auto b=atom(depth);
            if (op=="==="_L1 || op=="!=="_L1) return (a==b)==(op=="==="_L1);
            bool ok1=true,ok2=true;
            const double x=number(a,ok1), y=number(b,ok2);
            if (op=="=="_L1 || op=="!="_L1) {
                const bool same=a.type()==b.type() ? a==b : ok1 && ok2 && x==y;
                return same==(op=="=="_L1);
            }
            int order;
            if (a.isString() && b.isString()) order=QString::compare(a.toString(),b.toString());
            else if (ok1 && ok2) order=(x>y)-(x<y);
            else return false;
            if (op=="<"_L1) return order<0;
            if (op=="<="_L1) return order<=0;
            if (op==">"_L1) return order>0;
            return order>=0;
        }
        return a;
    }
    QJsonValue atom(int depth)
    {
        if (depth>24 || ++nodes>256) fail("Condition is too complex");
        if (eat("!"_L1)) return !truth(atom(depth+1));
        if (eat("("_L1)) {
            const auto v=expression(depth+1);
            if (!eat(")"_L1)) fail("Expected closing parenthesis");
            return v;
        }
        if (pos>=text.size()) fail("Expected a value");
        const auto c=text.at(pos);
        if (c=='"' || c=='\'') {
            ++pos;
            QString value;
            while (pos<text.size()) {
                auto ch=text.at(pos++);
                if (ch==c) return value;
                if (ch=='\\') {
                    if (pos==text.size()) fail("Incomplete escape");
                    ch=text.at(pos++);
                    if (ch=='n') ch='\n';
                    else if (ch=='t') ch='\t';
                    else if (ch=='r') ch='\r';
                    else if (ch!='"' && ch!='\'' && ch!='\\') fail("Unsupported escape");
                }
                value+=ch;
            }
            fail("Unterminated string");
        }
        if (c.isDigit() || c=='-' || c=='+' || c=='.') {
            static const QRegularExpression decimal(R"([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)");
            const auto m=decimal.match(text,pos,QRegularExpression::NormalMatch,QRegularExpression::AnchorAtOffsetMatchOption);
            bool ok=false;
            const auto n=m.captured().toDouble(&ok);
            if (!ok || !std::isfinite(n)) fail("Invalid number");
            pos=m.capturedEnd();
            return n;
        }
        const auto start=pos;
        while (pos<text.size() && (text.at(pos).isLetterOrNumber() || text.at(pos)=='_' || text.at(pos)=='$')) ++pos;
        if (pos==start) fail("Expected property.value");
        const auto key=text.mid(start,pos-start);
        if (key=="true" || key=="false") return key=="true";
        if (!eat("."_L1) || !eat("value"_L1)) fail("Expected property.value");
        if (!keys.contains(key)) keys.append(key);
        if (!controls.contains(key)) {
            missing=true;
            fail("Unknown property: "+key);
        }
        const auto value=controls.value(key).toObject().value("value");
        if (!value.isBool() && !value.isString() && !value.isDouble()) fail("The property has no scalar value");
        return value;
    }
};
} // namespace

QJsonObject displayCondition(const QJsonObject &controls,const QString &text)
{
    return Condition(text,controls).run();
}
} // namespace wpe::scene
