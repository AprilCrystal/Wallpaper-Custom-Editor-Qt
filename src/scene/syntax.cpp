// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scripts.h"
#include "watchpoints.h"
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

static auto parse(Source &input)
{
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

    return tree;
}

QJsonObject check(const QString &source,bool includeTokens)
{
    validateSource(source);
    Source input{source,{}};
    auto tree=parse(input);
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
        if (type=="member_expression"_L1 && input.token(node,48)=="engine.canvasSize") {
            // In a native 2.8.52 isolation test, reading the canvas at module
            // initialization prevented update from firing. Avoid guessing about
            // getters and callbacks which the engine may invoke later.
            auto parent=ts_node_parent(node);
            while (!ts_node_is_null(parent) && !ts_node_eq(parent,root)) {
                const auto t=QLatin1StringView(ts_node_type(parent));
                if (t=="statement_block"_L1 || t=="arrow_function"_L1 || t=="class_body"_L1) break;
                parent=ts_node_parent(parent);
            }
            if (ts_node_eq(parent,root))
                issue(node,"early-canvas","模块初始化时画布可能尚不可用，建议在 init 或 update 中读取",true);
        }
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

QJsonObject Callback::describe() const
{
    QJsonArray lines,returns;
    for (auto i=statements.constBegin();i!=statements.constEnd();++i) lines.append(i.key());
    for (const auto &site : exits) returns.append(site.line);
    return {{"name",name},{"line",line},{"endLine",endLine},{"lines",lines},{"returns",returns},
            {"parameters",QJsonArray::fromStringList(parameters)},{"variables",QJsonArray::fromStringList(variables)}};
}

QList<Callback> callbacks(const QString &source)
{
    if (!check(source).value("ok").toBool())
        throw Error("Fix syntax errors before debugging the script");
    Source input{source,{}};
    auto tree=parse(input);
    const auto root=ts_tree_root_node(tree.get());
    QList<Callback> result;
    auto kind=[](TSNode node) { return ts_node_is_null(node) ? QLatin1StringView{} : QLatin1StringView(ts_node_type(node)); };
    auto start=[](TSNode node){return int(ts_node_start_byte(node)/2);};
    auto end=[](TSNode node){return int(ts_node_end_byte(node)/2);};
    auto line=[](TSNode node){return int(ts_node_start_point(node).row)+1;};
    for (uint32_t i=0;i<ts_node_named_child_count(root);++i) {
        const auto statement=ts_node_named_child(root,i);
        if (kind(statement)!="export_statement"_L1) continue;
        const auto fn=ts_node_child_by_field_name(statement,"declaration",11);
        if (kind(fn)!="function_declaration"_L1 || kind(ts_node_child(fn,0))=="async"_L1) continue;
        const auto name=ts_node_child_by_field_name(fn,"name",4);
        const auto body=ts_node_child_by_field_name(fn,"body",4);
        const auto params=ts_node_child_by_field_name(fn,"parameters",10);
        if (kind(name)!="identifier"_L1 || end(name)-start(name)>128 || kind(body)!="statement_block"_L1) continue;
        if (result.size()>=256) throw Error("Too many script callbacks");
        Callback item;
        item.name=input.token(name);
        item.line=line(fn);
        item.endLine=int(ts_node_end_point(body).row)+1;
        item.bodyStart=start(body)+1;
        item.bodyEnd=end(body)-1;
        if (!ts_node_is_null(params)) {
            for (uint32_t j=0;j<ts_node_named_child_count(params) && item.parameters.size()<64;++j) {
                auto p=ts_node_named_child(params,j);
                if (kind(p)=="assignment_pattern"_L1) p=ts_node_child_by_field_name(p,"left",4);
                if (kind(p)=="identifier"_L1) item.parameters.append(input.token(p));
            }
        }
        // Preserve the directive prologue of a strict function. Nested functions
        // have a different invocation, return value and set of local variables.
        for (uint32_t j=0;j<ts_node_named_child_count(body);++j) {
            const auto child=ts_node_named_child(body,j);
            if (kind(child)=="comment"_L1) continue;
            if (kind(child)!="expression_statement"_L1 || kind(ts_node_named_child(child,0))!="string"_L1) break;
            item.bodyStart=end(child);
        }
        auto cursor=ts_tree_cursor_new(body);
        int depth=0;
        for (;;) {
            const auto n=ts_tree_cursor_current_node(&cursor);
            const auto t=kind(n);
            const bool nested=t=="function_declaration"_L1 || t=="function_expression"_L1 ||
                t=="arrow_function"_L1 || t=="generator_function"_L1 || t=="generator_function_declaration"_L1 ||
                t=="class_declaration"_L1 || t=="class"_L1 || t=="method_definition"_L1;
            if (!nested && depth && ts_node_is_named(n) && start(n)>=item.bodyStart) {
                const int row=line(n);
                if (kind(ts_node_parent(n))=="statement_block"_L1 && t!="statement_block"_L1 &&
                    (t.endsWith("_statement"_L1) || t=="lexical_declaration"_L1 || t=="variable_declaration"_L1) &&
                    !item.statements.contains(row))
                    item.statements.insert(row,start(n));
                if (t=="variable_declarator"_L1 && item.variables.size()<256) {
                    const auto id=ts_node_child_by_field_name(n,"name",4);
                    if (kind(id)=="identifier"_L1 && !item.variables.contains(input.token(id)))
                        item.variables.append(input.token(id));
                }
                if (t=="return_statement"_L1) {
                    Callback::Exit site{row,start(n),end(n),-1,-1};
                    for (uint32_t j=0;j<ts_node_named_child_count(n);++j) {
                        const auto expr=ts_node_named_child(n,j);
                        if (kind(expr)=="comment"_L1) continue;
                        site.expressionStart=start(expr);
                        site.expressionEnd=end(expr);
                        break;
                    }
                    item.exits.append(site);
                }
            }
            if (!nested && ts_tree_cursor_goto_first_child(&cursor)) {++depth;continue;}
            while (depth && !ts_tree_cursor_goto_next_sibling(&cursor)) {ts_tree_cursor_goto_parent(&cursor);--depth;}
            if (!depth) break;
        }
        ts_tree_cursor_delete(&cursor);
        result.append(item);
    }
    return result;
}

QJsonObject watchBaseline(const QJsonObject &property,const QJsonObject &controls,const QString &expression)
{
    QJsonObject out;
    QJsonValue binding;
    if (expression=="$return" || expression.startsWith("$return.")) {
        out.insert("stored",property.value("fallback"));
        binding=property.value("user");
    } else if (expression.startsWith("scriptProperties.")) {
        const auto input=property.value("scriptproperties").toObject().value(expression.section('.',1,1));
        if (input.isObject()) {
            out.insert("stored",input.toObject().value("value"));
            binding=input.toObject().value("user");
        } else out.insert("stored",input);
    } else if (expression.startsWith("engine.userProperties.")) {
        binding=expression.section('.',2,2);
    }
    const auto user=binding.isString() ? binding.toString() : binding.toObject().value("name").toString();
    if (!user.isEmpty()) {
        out.insert("user",user);
        out.insert("projectDefault",controls.value(user).toObject().value("value"));
    }
    return out;
}

QJsonObject watchpoints(const QString &source)
{
    QJsonArray events;
    for (const auto &cb : callbacks(source)) events.append(cb.describe());
    return {{"sha256",fingerprint(source)},{"events",events}};
}
} // namespace wpe::scene::script
