// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "jsonedit.h"
#include "pkg/archive.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace wpe::scene::json {
using pkg::Error;

QJsonObject object(const QByteArray &raw, const QString &label)
{
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(raw, &error);
    if (!doc.isObject() || !raw.isValidUtf8())
        throw Error(label + ": expected a UTF-8 JSON object (" + error.errorString() + ")");
    return doc.object();
}

QString escape(QString token)
{
    return token.replace("~", "~0").replace("/", "~1");
}

QStringList splitPointer(const QString &pointer)
{
    if (pointer.isEmpty())
        return {};
    static const QRegularExpression badEscape("~(?![01])");
    if (!pointer.startsWith('/') || badEscape.match(pointer).hasMatch())
        throw Error("Invalid JSON pointer: " + pointer);
    auto tokens = pointer.mid(1).split('/');
    for (auto &token : tokens)
        token.replace("~1", "/").replace("~0", "~");
    return tokens;
}

QJsonValue at(QJsonValue root, const QStringList &path)
{
    for (const auto &key : path) {
        if (root.isArray()) {
            bool ok;
            const int i = key.toInt(&ok);
            if (!ok || i < 0 || QString::number(i) != key || i >= root.toArray().size())
                throw Error("Invalid array index: " + key);
            root = root.toArray().at(i);
        } else if (root.isObject() && root.toObject().contains(key)) {
            root = root.toObject().value(key);
        } else {
            throw Error("Property not found: " + key);
        }
    }
    return root;
}

namespace {
// QJsonDocument has already validated this input. Locate only the token to
// replace, preserving all other bytes (including scripts, precision and CRLF).
class Cursor {
public:
    explicit Cursor(const QByteArray &data) : bytes(data)
    {
        if (bytes.startsWith("\xef\xbb\xbf"))
            pos = 3;
        space();
    }

    void descend(const QString &key)
    {
        const bool dict = current() == '{';
        if (!dict && current() != '[')
            throw Error("Expected a JSON container");
        ++pos;
        space();
        int i = 0;
        while (current() != '}' && current() != ']') {
            bool hit;
            if (dict) {
                const auto start = pos;
                skipString();
                const auto quoted = bytes.mid(start, pos - start);
                hit = QJsonDocument::fromJson('[' + quoted + ']').array().at(0).toString() == key;
                space();
                if (current() != ':')
                    throw Error("Invalid object member");
                ++pos;
                space();
            } else {
                hit = QString::number(i++) == key;
            }
            if (hit)
                return;
            skipValue();
            space();
            if (current() != ',')
                break;
            ++pos;
            space();
        }
        throw Error("Cannot locate JSON token: " + key);
    }

    // Keys are decoded before comparison, including JSON escapes. This
    // stricter reader is used for loose descriptors that select local files.
    void checkKeys(int depth,int &remaining)
    {
        if (depth>96 || --remaining<0) throw Error("JSON nesting or item count exceeds limits");
        const auto ch=current();
        if (ch!='{' && ch!='[') { skipValue(); return; }
        const bool dict=ch=='{';
        ++pos;
        space();
        QSet<QString> seen;
        while (current()!=(dict ? '}' : ']')) {
            if (dict) {
                const auto start=pos;
                skipString();
                const auto key=QJsonDocument::fromJson('['+bytes.mid(start,pos-start)+']').array().at(0).toString();
                if (seen.contains(key)) throw Error("Ambiguous duplicate JSON key: "+key.left(128));
                seen.insert(key);
                space();
                if (current()!=':') throw Error("Invalid JSON member");
                ++pos;
                space();
            }
            checkKeys(depth+1,remaining);
            space();
            if (current()!=',') break;
            ++pos;
            space();
        }
        if (current()!=(dict ? '}' : ']')) throw Error("Invalid JSON structure");
        ++pos;
    }

    void skipValue()
    {
        int depth = 0;
        do {
            const char c = current();
            if (c == '"') {
                skipString();
            } else if (c == '[' || c == '{') {
                ++depth;
                ++pos;
            } else if (c == ']' || c == '}') {
                --depth;
                ++pos;
            } else if (depth > 0) {
                ++pos;
            } else {
                while (pos < bytes.size() && !QByteArrayView(",]} \t\r\n").contains(bytes[pos]))
                    ++pos;
            }
        } while (depth > 0);
    }

    Patch removeMember(const QString &key)
    {
        if (current()!='{') throw Error("Expected a JSON object");
        ++pos;
        space();
        qsizetype previous=-1;
        while (current()!='}') {
            const auto begin=pos;
            skipString();
            const auto quoted=bytes.mid(begin,pos-begin);
            const bool hit=QJsonDocument::fromJson('['+quoted+']').array().at(0).toString()==key;
            space();
            if (current()!=':') throw Error("Invalid JSON member");
            ++pos;
            space();
            skipValue();
            const auto end=pos;
            space();
            if (hit) {
                const auto start=previous<0 ? begin : previous;
                const auto stop=previous<0 && current()==',' ? pos+1 : end;
                return {start,bytes.mid(start,stop-start),{}};
            }
            if (current()!=',') break;
            previous=pos++;
            space();
        }
        throw Error("Missing JSON member: "+key);
    }

    QHash<qint64, QByteArray> objects(const QJsonArray &before,QHash<qint64,qsizetype> *offsets=nullptr)
    {
        if (current() != '[') throw Error("Expected objects array");
        QHash<qint64,QByteArray> original;
        ++pos;
        space();
        for (const auto &item : before) {
            const auto start = pos;
            skipValue();
            const auto id=item.toObject().value("id").toInteger();
            original.insert(id,bytes.mid(start,pos-start));
            if (offsets) offsets->insert(id,start);
            space();
            if (current()==',') { ++pos; space(); }
        }
        if (current()!=']') throw Error("Ambiguous object array");
        ++pos;
        return original;
    }

    qsizetype pos = 0;

private:
    char current() const
    {
        if (pos >= bytes.size())
            throw Error("Unexpected end of JSON");
        return bytes[pos];
    }
    void space()
    {
        while (pos < bytes.size() && QByteArrayView(" \t\r\n").contains(bytes[pos]))
            ++pos;
    }
    void skipString()
    {
        if (current() != '"')
            throw Error("Expected a JSON string");
        ++pos;
        while (current() != '"')
            pos += current() == '\\' ? 2 : 1;
        ++pos;
    }
    const QByteArray &bytes;
};
} // namespace

QJsonObject uniqueObject(const QByteArray &raw,const QString &label)
{
    const auto result=object(raw,label);
    int remaining=200000;
    Cursor(raw).checkKeys(0,remaining);
    return result;
}

QList<Patch> objectFlags(const QByteArray &raw,const QJsonArray &before,const QJsonArray &after,const QString &name)
{
    Cursor cursor(raw);
    cursor.descend("objects");
    QHash<qint64,qsizetype> starts;
    const auto values=cursor.objects(before,&starts);
    QList<Patch> changes;
    for (int i=0;i<before.size();++i) {
        const auto original=before.at(i).toObject();
        const auto key=original.value("id").toInteger();
        const auto old=original.value(name),flag=after.at(i).toObject().value(name);
        if (old==flag) continue;
        if (!flag.isBool() || (!old.isUndefined() && !old.isBool()))
            throw Error("Unsupported layer flag metadata: "+name);
        auto patch=old.isUndefined() ? insertMembers(values.value(key),{},{{name,flag}})
                                     : replacement(values.value(key),{name},flag);
        patch.offset+=starts.value(key);
        changes.append(patch);
    }
    return changes;
}

Patch reorderObjects(const QByteArray &raw, const QJsonArray &before, const QJsonArray &after)
{
    Cursor cursor(raw);
    cursor.descend("objects");
    const auto start = cursor.pos;
    const auto original = cursor.objects(before);
    QHash<qint64,QJsonObject> known;
    for (auto v : before) known.insert(v.toObject().value("id").toInteger(),v.toObject());
    QByteArray encoded("[");
    for (auto v : after) {
        const auto obj=v.toObject();
        const auto id=obj.value("id").toInteger();
        if (encoded.size()>1) encoded+=',';
        if (known.value(id)==obj) encoded+=original.value(id);
        else encoded+=QJsonDocument(obj).toJson(QJsonDocument::Compact);
    }
    return {start,raw.mid(start,cursor.pos-start),encoded+']'};
}

Patch replacement(const QByteArray &raw, const QStringList &path, const QJsonValue &value)
{
    Cursor cursor(raw);
    for (const auto &key : path)
        cursor.descend(key);
    const auto start = cursor.pos;
    cursor.skipValue();
    const auto wrapped = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return {start, raw.mid(start, cursor.pos - start), wrapped.mid(1, wrapped.size() - 2)};
}

static Patch appendToken(const QByteArray &raw, const QStringList &path, char opening, QByteArray extra)
{
    Cursor cursor(raw);
    for (const auto &key : path)
        cursor.descend(key);
    if (extra.isEmpty() || raw.at(cursor.pos) != opening)
        throw Error("Expected a value and matching JSON container");
    // Leave the original members, whitespace and numeric spellings untouched.
    const auto open = cursor.pos;
    cursor.skipValue();
    auto close = cursor.pos - 1;
    while (close > open + 1 && QByteArrayView(" \t\r\n").contains(raw.at(close - 1)))
        --close;
    if (close > open + 1)
        extra.prepend(',');
    return {close, {}, extra};
}

Patch removeMember(const QByteArray &raw,const QStringList &path,const QString &key)
{
    Cursor cursor(raw);
    for (const auto &name : path) cursor.descend(name);
    return cursor.removeMember(key);
}

Patch insertMembers(const QByteArray &raw, const QStringList &path, const QJsonObject &fields)
{
    const auto encoded = QJsonDocument(fields).toJson(QJsonDocument::Compact);
    return appendToken(raw, path, '{', encoded.mid(1, encoded.size() - 2));
}

Patch appendObjects(const QByteArray &raw,const QStringList &path,const QJsonArray &objects)
{
    const auto encoded=QJsonDocument(objects).toJson(QJsonDocument::Compact);
    return appendToken(raw,path,'[',encoded.mid(1,encoded.size()-2));
}

Patch appendObject(const QByteArray &raw, const QStringList &path, const QJsonObject &object)
{
    return appendToken(raw, path, '[', QJsonDocument(object).toJson(QJsonDocument::Compact));
}
} // namespace wpe::scene::json
