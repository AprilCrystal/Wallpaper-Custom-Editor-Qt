// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scripts.h"
#include "pkg/archive.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QSet>
#include <memory>
#include <tree_sitter/api.h>

extern "C" const TSLanguage *tree_sitter_javascript();

namespace wpe::scene::script {
namespace {
using pkg::Error;
using namespace Qt::StringLiterals;

void validateSource(const QString &s)
{
    if (s.size()>MaxUnits) throw Error("Script is longer than 262144 UTF-16 units");
    if (!s.isValidUtf16() || s.contains(QChar::Null)) throw Error("Invalid character in script");
}

struct Source {
    const QString &text;
    QElapsedTimer clock;

    static const char *read(void *payload,uint32_t offset,TSPoint,uint32_t *length)
    {
        const auto &s=static_cast<Source *>(payload)->text;
        *length=offset>=s.size()*2 ? 0 : uint32_t(s.size()*2)-offset;
        return *length ? reinterpret_cast<const char *>(s.utf16())+offset : nullptr;
    }
    static bool expired(TSParseState *state)
    {
        return static_cast<Source *>(state->payload)->clock.elapsed()>900;
    }
    QString token(TSNode node,int max=140) const
    {
        const int pos=ts_node_start_byte(node)/2, size=int(ts_node_end_byte(node)/2)-pos;
        return text.mid(pos,qMin(size,max));
    }
};

QJsonObject position(TSNode n)
{
    const auto p=ts_node_start_point(n);
    const int pos=ts_node_start_byte(n)/2;
    return {{"line",int(p.row)+1},{"column",int(p.column/2)+1},{"start",pos},
            {"length",int(ts_node_end_byte(n)/2)-pos}};
}

QString style(QLatin1StringView type,TSNode node)
{
    if (type=="comment"_L1 || type=="hash_bang_line"_L1) return "comment";
    if (type=="string"_L1 || type=="string_fragment"_L1 || type=="escape_sequence"_L1 ||
        type=="regex"_L1 || (type.size()==1 && type.at(0)==QLatin1Char(96))) return "string";
    if (type=="number"_L1 || type=="true"_L1 || type=="false"_L1 || type=="null"_L1 ||
        type=="undefined"_L1) return "literal";
    if (type=="identifier"_L1 || type=="property_identifier"_L1) {
        const auto p=ts_node_parent(node);
        if (ts_node_is_null(p)) return {};
        const auto t=QLatin1StringView(ts_node_type(p));
        if (t=="function_declaration"_L1 || t=="method_definition"_L1 || t=="function_expression"_L1 ||
            (t=="call_expression"_L1 && ts_node_eq(ts_node_child_by_field_name(p,"function",8),node)))
            return "function";
        if (type=="property_identifier"_L1) {
            const auto gp=ts_node_parent(p);
            if (!ts_node_is_null(gp) && QLatin1StringView(ts_node_type(gp))=="call_expression"_L1 &&
                ts_node_eq(ts_node_child_by_field_name(gp,"function",8),p)) return "function";
            return "property";
        }
        return "identifier";
    }
    if (!ts_node_is_named(node) && type.size() && QChar(type.at(0)).isLetter()) return "keyword";
    return {};
}

bool word(QChar c)
{
    return c.isLetterOrNumber() || c=='_' || c=='$' || c.isMark();
}
} // namespace

QString fingerprint(const QString &source)
{
    return QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(),QCryptographicHash::Sha256).toHex());
}

QJsonObject check(const QString &source,bool includeTokens)
{
    validateSource(source);
    Source input{source,{}};
    input.clock.start();
    std::unique_ptr<TSParser,decltype(&ts_parser_delete)> parser(ts_parser_new(),ts_parser_delete);
    if (!parser || !ts_parser_set_language(parser.get(),tree_sitter_javascript()))
        throw Error("Incompatible JavaScript grammar");
    const TSInput bytes{&input,&Source::read,
        Q_BYTE_ORDER==Q_LITTLE_ENDIAN ? TSInputEncodingUTF16LE : TSInputEncodingUTF16BE,nullptr};
    const TSParseOptions options{&input,&Source::expired};
    std::unique_ptr<TSTree,decltype(&ts_tree_delete)> tree(
        ts_parser_parse_with_options(parser.get(),nullptr,bytes,options),ts_tree_delete);
    if (!tree) throw Error("Script parsing time limit exceeded");

    QJsonArray diagnostics,symbols,tokens,events;
    QSet<QString> exported;
    int count=0,errors=0;
    bool clipped=false;
    const auto root=ts_tree_root_node(tree.get());
    const auto issue=[&](TSNode node,const QString &code,const QString &message,bool warning=false) {
        if (!warning) ++errors;
        if (diagnostics.size()>=128) { clipped=true; return; }
        auto d=position(node);
        d.insert("severity",warning ? "warning" : "error");
        d.insert("code",code);
        d.insert("message",message);
        diagnostics.append(d);
    };
    auto cursor=ts_tree_cursor_new(root);
    int depth=0;
    // A cursor avoids recursive calls even for deeply nested expressions.
    for (;;) {
        if (++count>350000 || depth>1024) {
            ts_tree_cursor_delete(&cursor);
            throw Error("Script syntax tree exceeds the complexity limit");
        }
        const auto node=ts_tree_cursor_current_node(&cursor);
        const auto type=QLatin1StringView(ts_node_type(node));
        if (ts_node_is_missing(node))
            issue(node,"missing","缺少 "+QString(type));
        else if (ts_node_is_error(node))
            issue(node,"syntax","语法错误    "+input.token(node,48).simplified());
        if (type=="function_declaration"_L1 || type=="variable_declarator"_L1 ||
            type=="class_declaration"_L1 || type=="generator_function_declaration"_L1) {
            const auto id=ts_node_child_by_field_name(node,"name",4);
            if (!ts_node_is_null(id) && QLatin1StringView(ts_node_type(id))=="identifier"_L1) {
                const auto key=input.token(id,512);
                const bool variable=type=="variable_declarator"_L1;
                auto parent=ts_node_parent(node);
                if (variable && !ts_node_is_null(parent)) parent=ts_node_parent(parent);
                const bool exposed=!ts_node_is_null(parent) && QLatin1StringView(ts_node_type(parent))=="export_statement"_L1;
                const bool global=exposed || (!ts_node_is_null(parent) && ts_node_eq(parent,root));
                if (exposed) {
                    if (exported.contains(key)) issue(id,"duplicate-export","重复导出    "+key.left(64));
                    exported.insert(key);
                    if (!variable && events.size()<512) events.append(key);
                }
                if (symbols.size()<2048) {
                    auto location=position(id);
                    location.insert("name",key);
                    location.insert("kind",variable ? "variable" : type=="class_declaration"_L1 ? "class" : "function");
                    location.insert("global",global);
                    location.insert("export",exposed);
                    location.insert("end",int(ts_node_end_byte(node)/2));
                    symbols.append(location);
                } else clipped=true;
            }
        }
        const bool indivisible=type=="string"_L1 || type=="regex"_L1 || type=="comment"_L1;
        if (includeTokens && (indivisible || !ts_node_child_count(node)) && !ts_node_is_missing(node)) {
            auto kind=style(type,node);
            if (kind=="identifier") {
                static const QSet<QString> native{"thisLayer","thisScene","engine","input","shared","scriptProperties",
                    "createScriptProperties","thisProperty","renderContext","localStorage","console","Vec2","Vec3","Vec4"};
                if (native.contains(input.token(node))) kind="native";
                else kind.clear();
            }
            if (!kind.isEmpty()) {
                if (tokens.size()<50000) {
                    auto item=position(node);
                    item.insert("kind",kind);
                    tokens.append(item);
                } else clipped=true;
            }
        }
        if ((!indivisible || ts_node_has_error(node)) && ts_tree_cursor_goto_first_child(&cursor)) {
            ++depth;
            continue;
        }
        while (depth && !ts_tree_cursor_goto_next_sibling(&cursor)) {
            ts_tree_cursor_goto_parent(&cursor);
            --depth;
        }
        if (!depth) break;
    }
    ts_tree_cursor_delete(&cursor);
    if (ts_node_has_error(root) && !errors) issue(root,"syntax","脚本语法未通过检查");
    if (!errors && exported.isEmpty()) issue(root,"no-export","未检测到导出的事件函数",true);
    QJsonObject result{{"ok",errors==0},{"diagnostics",diagnostics},{"events",events},{"symbols",symbols},
                       {"length",source.size()},{"lines",source.count('\n')+1},{"errors",errors},
                       {"truncated",clipped},{"sha256",fingerprint(source)}};
    if (includeTokens) result.insert("tokens",tokens);
    return result;
}

QJsonObject find(const QString &source,const QString &query,Qt::CaseSensitivity sensitivity,
                 bool wholeWord,const QJsonValue &replacement)
{
    validateSource(source);
    if (query.isEmpty() || query.size()>4096 || !query.isValidUtf16()) throw Error("Supply a search term of 1 to 4096 characters");
    const bool replacing=!replacement.isUndefined();
    const auto insert=replacement.toString();
    if (replacing && !replacement.isString()) throw Error("Replacement must be text");
    if (replacing) validateSource(insert);
    int start=0,previous=0,line=1,base=0;
    QString updated;
    QJsonArray matches;
    while ((start=source.indexOf(query,start,sensitivity))!=-1) {
        const int end=start+query.size();
        if (wholeWord && ((start && word(source.at(start-1))) ||
            (end<source.size() && word(source.at(end))))) { ++start; continue; }
        if (matches.size()>=16384) throw Error("More than 16384 matches, narrow the search");
        for (int n=matches.isEmpty() ? 0 : matches.last().toObject().value("start").toInt();n<start;++n)
            if (source.at(n)=='\n') {++line; base=n+1;}
        matches.append(QJsonObject{{"start",start},{"length",query.size()},{"line",line},{"column",start-base+1}});
        if (replacing) {
            if (updated.size()+start-previous+insert.size()>MaxUnits) throw Error("Replacement too long");
            updated+=QStringView(source).mid(previous,start-previous);
            updated+=insert;
        }
        start=previous=end;
    }
    QJsonObject result{{"matches",matches},{"count",matches.size()}};
    if (replacing) {
        updated+=QStringView(source).mid(previous);
        validateSource(updated);
        result.insert("source",updated);
    }
    return result;
}
} // namespace wpe::scene::script
