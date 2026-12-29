// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "jsonedit.h"
#include "pkg/archive.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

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

    QHash<qint64, QByteArray> objects(const QJsonArray &before)
    {
        if (current() != '[') throw Error("Expected objects array");
        QHash<qint64,QByteArray> original;
        ++pos;
        space();
        for (const auto &item : before) {
            const auto start = pos;
            skipValue();
            original.insert(item.toObject().value("id").toInteger(), bytes.mid(start,pos-start));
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

Patch insertMembers(const QByteArray &raw, const QStringList &path, const QJsonObject &fields)
{
    const auto encoded = QJsonDocument(fields).toJson(QJsonDocument::Compact);
    return appendToken(raw, path, '{', encoded.mid(1, encoded.size() - 2));
}

Patch appendObject(const QByteArray &raw, const QStringList &path, const QJsonObject &object)
{
    return appendToken(raw, path, '[', QJsonDocument(object).toJson(QJsonDocument::Compact));
}
} // namespace wpe::scene::json
