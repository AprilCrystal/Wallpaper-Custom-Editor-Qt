// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "websyntax.h"
#include "web.h"
#include "pkg/archive.h"
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <memory>
#include <tree_sitter/api.h>

extern "C" const TSLanguage *tree_sitter_html();
extern "C" const TSLanguage *tree_sitter_css();
extern "C" const TSLanguage *tree_sitter_javascript();

namespace wpe::project::web {
using pkg::Error;
namespace {
constexpr int MaxNodes=180000,MaxLinks=4096,MaxTokens=20000,MaxDiagnostics=100,MaxTarget=4096;

QString type(TSNode node)
{
    return ts_node_is_null(node) ? QString() : QString::fromLatin1(ts_node_type(node));
}

TSNode child(TSNode node,int index=0)
{
    return ts_node_is_null(node) ? TSNode{} : ts_node_named_child(node,index);
}

TSNode field(TSNode node,QByteArrayView key)
{
    return ts_node_is_null(node) ? TSNode{} : ts_node_child_by_field_name(node,key.data(),uint32_t(key.size()));
}

QString unquote(QString value)
{
    if (value.size()>=2 && value.front()==value.back() &&
        (value.front()=='\'' || value.front()=='"' || value.front()=='`'))
        return value.mid(1,value.size()-2);
    return value;
}

QString htmlValue(QString value)
{
    static const QRegularExpression escaped(R"(&#([xX][a-fA-F0-9]{1,6}|[0-9]{1,7});)");
    QString result;
    qsizetype start=0;
    for (const auto &match : escaped.globalMatch(value)) {
        result+=value.mid(start,match.capturedStart()-start);
        auto code=match.captured(1);
        bool hex=code.startsWith('x',Qt::CaseInsensitive);
        const char32_t point=code.mid(hex ? 1 : 0).toUInt(nullptr,hex ? 16 : 10);
        result+=QString::fromUcs4(&point,1);
        start=match.capturedEnd();
    }
    result+=value.mid(start);
    return result.replace("&quot;","\"").replace("&apos;","'").replace("&lt;","<").replace("&gt;",">")
                 .replace("&sol;","/").replace("&colon;",":").replace("&period;",".").replace("&amp;","&");
}

QString style(const QString &name)
{
    if (name=="comment") return "comment";
    if (name=="attribute_value" || name=="plain_value" || name=="string" || name=="template_string" ||
        name=="string_value" || name=="regex") return "string";
    if (name=="tag_name" || name=="function_name" || name=="class_name") return "function";
    if (name=="attribute_name" || name=="property_name" || name=="property_identifier" || name=="id_name")
        return "property";
    if (name=="number" || name=="false" || name=="true" || name=="null" || name=="color_value" ||
        name=="integer_value" || name=="float_value") return "literal";
    static const QSet<QString> keywords{"import","export","let","const","var","async","await","return","if",
        "else","for","function","class","new","this","while","break","continue","try","catch","throw","in",
        "of","from","switch","case","default","extends","@media","@import","doctype"};
    return keywords.contains(name) ? "keyword" : QString();
}

struct Input {
    const QString &text;
    QElapsedTimer &timer;
    static const char *supply(void *data,uint32_t offset,TSPoint,uint32_t *remaining)
    {
        const auto &value=static_cast<Input *>(data)->text;
        *remaining=offset>=value.size()*2 ? 0 : uint32_t(value.size()*2)-offset;
        return *remaining ? reinterpret_cast<const char *>(value.utf16())+offset : nullptr;
    }
    static bool expired(TSParseState *state)
    {
        return static_cast<Input *>(state->payload)->timer.elapsed()>1500;
    }
};

struct Walk {
    Inspection result;
    QElapsedTimer timer;
    int budget=MaxNodes;
    bool colors=false;

    void parse(const QString &lang,const QString &text,int offset=0,int row=0,int column=0)
    {
        const TSLanguage *grammar=lang=="html" ? tree_sitter_html() :
                                  lang=="css" ? tree_sitter_css() : tree_sitter_javascript();
        std::unique_ptr<TSParser,decltype(&ts_parser_delete)> parser(ts_parser_new(),ts_parser_delete);
        if (!parser || !ts_parser_set_language(parser.get(),grammar))
            throw Error("Incompatible Web grammar: "+lang);
        Input input{text,timer};
        TSInput bytes{&input,&Input::supply,
            Q_BYTE_ORDER==Q_LITTLE_ENDIAN ? TSInputEncodingUTF16LE : TSInputEncodingUTF16BE,nullptr};
        TSParseOptions options{&input,&Input::expired};
        std::unique_ptr<TSTree,decltype(&ts_tree_delete)> tree(
            ts_parser_parse_with_options(parser.get(),nullptr,bytes,options),ts_tree_delete);
        if (!tree) { result.incomplete=true; return; }
        auto token=[&](TSNode node,int max=MaxTarget+2) {
            if (ts_node_is_null(node)) return QString();
            int length=int(ts_node_end_byte(node)-ts_node_start_byte(node))/2;
            return text.mid(ts_node_start_byte(node)/2,qMin(length,max));
        };
        auto point=[&](TSNode node) {
            auto p=ts_node_start_point(node);
            return Reference{{},{},row+int(p.row)+1,(p.row ? 0 : column)+int(p.column)/2+1,
                             offset+int(ts_node_start_byte(node))/2};
        };
        auto ref=[&](const QString &kind,TSNode n,const QString &value,bool runtime=false,bool page=false) {
            if (ts_node_is_null(n)) return;
            if (result.references.size()>=MaxLinks) { result.incomplete=true; return; }
            auto item=point(n);
            item.kind=kind;
            item.value=value.trimmed();
            item.documentRelative=page;
            item.runtime=runtime;
            if (item.value.startsWith("data:",Qt::CaseInsensitive)) item.value="data:";
            if (item.value.size()>MaxTarget) {
                item.runtime=true;
                item.value.clear();
                result.incomplete=true;
            }
            if (!item.value.isEmpty() || item.runtime) result.references.append(item);
        };
        auto scriptRef=[&](const QString &kind,TSNode value,bool page) {
            auto literal=token(value);
            bool dynamic=type(value)!="string" && !(type(value)=="template_string" && !literal.contains("${"));
            if (!dynamic && literal.contains('\\')) {
                QJsonParseError error;
                const auto parsed=QJsonDocument::fromJson("["+literal.toUtf8()+"]",&error).array();
                dynamic=error.error!=QJsonParseError::NoError || parsed.isEmpty() || !parsed.first().isString();
                if (!dynamic) literal=parsed.first().toString();
            } else literal=unquote(literal);
            ref(kind,value,dynamic ? QString() : literal,dynamic,page);
        };
        auto htmlTag=[&](TSNode node) {
            const auto tag=token(child(node),64).toLower();
            const auto attrs=ts_node_named_child_count(node);
            for (uint32_t i=1;i<attrs;++i) {
                if (i>512 || timer.elapsed()>1500) { result.incomplete=true; break; }
                const auto attribute=ts_node_named_child(node,i);
                const auto name=token(child(attribute),64).toLower();
                const auto valueNode=child(attribute,1);
                if (ts_node_is_null(valueNode)) continue;
                const auto raw=htmlValue(unquote(token(valueNode)));
                if (name=="style") {
                    static const QRegularExpression url(R"(url\(\s*([^)]+)\))",QRegularExpression::CaseInsensitiveOption);
                    for (const auto &match : url.globalMatch(raw)) ref("style",valueNode,unquote(match.captured(1).trimmed()));
                } else if (name=="srcset") {
                    if (raw.startsWith("data:",Qt::CaseInsensitive)) ref("srcset",valueNode,"data:");
                    else for (const auto &image : raw.split(',',Qt::SkipEmptyParts))
                        ref("srcset",valueNode,image.simplified().section(' ',0,0));
                } else if (name=="src" || name=="href" || name=="poster" || name=="xlink:href" ||
                           (name=="data" && tag=="object")) {
                    const auto kind=tag=="base" && name=="href" ? QString("base") : tag+'.'+name;
                    ref(kind,valueNode,raw);
                }
            }
        };
        auto visit=[&](TSNode node) {
            const auto name=type(node);
            const auto pos=point(node);
            const auto length=int(ts_node_end_byte(node)-ts_node_start_byte(node))/2;
            if (ts_node_is_error(node) || ts_node_is_missing(node)) {
                if (result.diagnostics.size()<MaxDiagnostics)
                    result.diagnostics.append(QJsonObject{{"severity","error"},{"start",pos.start},{"length",length},
                        {"line",pos.line},{"column",pos.column},{"language",lang},
                        {"message",ts_node_is_missing(node) ? "缺少 "+name : QString("无法解析这段代码")}});
                else result.incomplete=true;
            }
            if (colors && length && result.tokens.size()<MaxTokens) {
                const auto kind=style(name);
                if (!kind.isEmpty())
                    result.tokens.append(QJsonObject{{"kind",kind},{"start",pos.start},{"length",length}});
            }
            if (lang=="html") {
                if (name=="start_tag" || name=="self_closing_tag") htmlTag(node);
                if (name=="raw_text") {
                    const auto parent=ts_node_parent(node);
                    const auto tag=type(parent);
                    if (tag=="style_element" || tag=="script_element") {
                        const auto header=token(child(parent));
                        if (tag=="script_element" && (header.contains("json",Qt::CaseInsensitive) ||
                            header.contains("shader",Qt::CaseInsensitive))) return;
                        parse(tag=="script_element" ? "javascript" : "css",token(node,MaxSyntax),
                              pos.start,pos.line-1,pos.column-1);
                    }
                }
            } else if (lang=="css") {
                if (name=="import_statement" && type(child(node))=="string_value")
                    ref("css.import",child(node),unquote(token(child(node))));
                if (name=="call_expression" && token(child(node),20).toLower()=="url") {
                    const auto args=child(node,1);
                    const auto value=token(args,MaxTarget+8);
                    if (value.startsWith('(') && value.endsWith(')')) {
                        const auto target=unquote(value.mid(1,value.size()-2).trimmed());
                        ref("css.url",args,target,target.startsWith("var("));
                    } else ref("css.url",args,value.startsWith("(data:") ? "data:" : value);
                }
            } else {
                if (name=="import_statement" || name=="export_statement")
                    scriptRef("js.module",field(node,"source"),false);
                if (name=="call_expression" || name=="new_expression") {
                    const auto f=token(field(node,name=="new_expression" ? "constructor" : "function"),80);
                    const auto args=field(node,"arguments");
                    if (f=="import" || f=="fetch" || f=="window.fetch" || f=="Worker" || f=="URL" || f=="Audio") {
                        const bool relativeToFile=f=="import" || (f=="URL" && token(child(args,1))=="import.meta.url");
                        scriptRef("js."+f,child(args),!relativeToFile);
                    } else if (f.endsWith(".setAttribute") &&
                               (unquote(token(child(args)))=="src" || unquote(token(child(args)))=="href"))
                        scriptRef("js.setAttribute",child(args,1),true);
                }
                if (name=="assignment_expression") {
                    const auto left=field(node,"left");
                    if (type(left)!="member_expression") return;
                    const auto property=token(field(left,"property"),50);
                    if (property=="src" || property=="href" || property=="poster")
                        scriptRef("js."+property,field(node,"right"),true);
                }
            }
        };
        auto cursor=ts_tree_cursor_new(ts_tree_root_node(tree.get()));
        while (true) {
            if (--budget<0 || timer.elapsed()>1500) { result.incomplete=true; break; }
            visit(ts_tree_cursor_current_node(&cursor));
            if (ts_tree_cursor_goto_first_child(&cursor)) continue;
            while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
                if (!ts_tree_cursor_goto_parent(&cursor)) {
                    ts_tree_cursor_delete(&cursor);
                    return;
                }
            }
        }
        ts_tree_cursor_delete(&cursor);
    }
};
} // namespace

Inspection inspect(const QString &lang,const QString &text,bool colors)
{
    if (text.size()>MaxSyntax || !text.isValidUtf16() || text.contains(QChar::Null))
        throw Error("Web analysis requires up to 1048576 UTF-16 units of valid text");
    if (lang!="html" && lang!="javascript" && lang!="css" && lang!="json" && lang!="text")
        throw Error("Unsupported Web syntax");
    Walk walk;
    walk.colors=colors;
    walk.timer.start();
    if (lang=="json") {
        QJsonParseError error;
        const auto utf8=text.toUtf8();
        // Qt 6.5 QJsonDocument accepts only arrays and objects at the root.
        const auto wrapper=QJsonDocument::fromJson("["+utf8+"]",&error);
        if (error.error!=QJsonParseError::NoError || wrapper.array().size()!=1) {
            if (error.error==QJsonParseError::NoError) error.error=QJsonParseError::IllegalValue;
            const auto left=QString::fromUtf8(utf8.left(qMax(0,error.offset-1)));
            walk.result.diagnostics.append(QJsonObject{{"severity","error"},{"message",error.errorString()},
                {"line",left.count('\n')+1},{"column",left.size()-left.lastIndexOf('\n')},
                {"start",left.size()},{"length",1},{"language",lang}});
        }
    } else if (lang!="text") walk.parse(lang,text);
    return std::move(walk.result);
}

QJsonObject analyze(const QString &language,const QString &text,bool tokens)
{
    const auto result=inspect(language,text,tokens);
    QJsonObject out{{"language",language},{"diagnostics",result.diagnostics},{"incomplete",result.incomplete},
                    {"references",result.references.size()}};
    if (tokens) {
        out.insert("tokens",result.tokens);
        out.insert("tokensLimited",result.tokens.size()>=MaxTokens);
    }
    return out;
}
} // namespace wpe::project::web
