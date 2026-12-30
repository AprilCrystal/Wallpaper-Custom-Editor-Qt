// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "project/movie.h"
#include "project/web.h"
#include "scene/recovery.h"
#include "project/wallpaper.h"
#include "moviefixture.h"
#include <QtTest>

using namespace wpe;
using namespace wpe::project;

namespace {
double xPosition(const QImage &frame)
{
    double sum=0;
    int pixels=0;
    for (int y=40;y<80;++y) {
        for (int x=0;x<frame.width();++x) {
            const auto pixel=frame.pixel(x,y);
            if (qGreen(pixel)>215 && qRed(pixel)>230) {
                sum+=x+.5;
                ++pixels;
            }
        }
    }
    return pixels<550 ? -1 : sum/pixels;
}
QByteArray read(const QString &name)
{
    QFile f(name);
    if (!f.open(QIODevice::ReadOnly)) throw pkg::Error("Test file missing");
    return f.readAll();
}
} // namespace

class StandaloneTest : public QObject {
    Q_OBJECT
private slots:
    void directProject()
    {
        QTemporaryDir tmp;
        QDir root(tmp.filePath("工程"));
        QVERIFY(root.mkpath("clips"));
        QVERIFY(root.mkpath("images"));
        const auto input=root.filePath("clips/海 边.mp4");
        QVERIFY(moviefixture::write(input,1));
        QVERIFY(moviefixture::draw(0).save(root.filePath("images/icon.jpg")));
        const auto file=root.filePath("project.json");
        const auto metadata=QByteArray::fromHex("efbbbf")+QByteArray(R"({
            "title": "Some", "file": "clips/海 边.mp4", "type": "video",
            "general":{"properties":{"schemecolor":{"type":"color","value":"0 0.5 1","extra":1}}},
            "preview":"images/icon.jpg", "workshopid":"test", "workshopurl":"local",
            "untouched" : [1.20000E+05,{"text":"script \\n"}]
        })").replace("\n","\r\n");
        pkg::writeNewFile(file,metadata);
        pkg::writeNewFile(root.filePath("private.txt"),"not part of the project");
        const auto bytes=read(input);
        Wallpaper w(file);
        QVERIFY(!w.dirty());
        QCOMPARE(w.status()["file"],"clips/海 边.mp4");
        QCOMPARE(w.status()["type"],"video");
        QCOMPARE(w.cover().size(),QSize(320,180));
        const auto settings=w.status();
        const auto edit=QJsonObject{{"values",QJsonObject{{"schemecolor","1 0 0"}}},
                               {"tags",QJsonArray{"Study","Sky"}},{"title","转场"},{"description","Line\n2"}};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.update({{"title","New"},{"values",QJsonObject{{"missing",1}}}}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.update({{"file","../other.mp4"}}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.update({{"tags",QJsonArray{"Wind","wind"}}}));
        QCOMPARE(w.status(),settings);
        w.update(edit);
        QCOMPARE(w.status()["undoCount"],1);
        QCOMPARE(w.controls()["schemecolor"].toObject()["value"],"1 0 0");
        QVERIFY(w.dirty());
        w.undo();
        QVERIFY(!w.dirty());
        w.redo();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.saveAs(root.filePath("unsafe")));
        QVERIFY(!QFileInfo::exists(root.filePath("unsafe")));
        w.previewProject(tmp.filePath("preview"));
        QVERIFY(w.dirty());
        const auto report=w.saveAs(tmp.filePath("saved"));
        QCOMPARE(report["files"],3);
        QCOMPARE(report["detached"].toArray().size(),2);
        QVERIFY(!w.dirty());
        const auto saved=read(tmp.filePath("saved/project.json"));
        QVERIFY(saved.startsWith(QByteArray::fromHex("efbbbf")));
        QVERIFY(saved.contains(R"("untouched" : [1.20000E+05,{"text":"script \\n"}])"));
        QVERIFY(!saved.contains("workshopid") && !saved.contains("workshopurl"));
        QVERIFY(!QFileInfo::exists(tmp.filePath("saved/private.txt")));
        QCOMPARE(read(tmp.filePath("saved/clips/海 边.mp4")),bytes);
        QCOMPARE(read(tmp.filePath("saved/images/icon.jpg")),read(root.filePath("images/icon.jpg")));
        QCOMPARE(read(file),metadata);
        QCOMPARE(read(input),bytes);
        Wallpaper reopened(tmp.filePath("saved"));
        QCOMPARE(reopened.metadata()["description"],"Line\n2");
        QCOMPARE(reopened.metadata()["title"],"转场");
        QCOMPARE(reopened.controls(),w.controls());
        w.trim({1000,3000,Range::Silent});
        QCOMPARE(w.status()["video"].toObject()["durationMs"],2000);
        QCOMPARE(w.status()["video"].toObject()["audioTracks"],0);
        QVERIFY(qAbs(xPosition(w.frame(0))-98)<1);
        QVERIFY(qAbs(xPosition(w.frame(0,true))-48)<1);
        w.undo();
        QVERIFY(!w.dirty());
        w.redo();
        QVERIFY(w.dirty());
        const auto old=w.status();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.trim({0,4001}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.saveAs(tmp.filePath("saved")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.replaceVideo(root.filePath("private.txt")));
        QCOMPARE(w.status(),old);
        w.trim({2000,4000});
        QVERIFY(qAbs(xPosition(w.frame(0))-148)<1);
        QCOMPARE(w.status()["video"].toObject()["audioTracks"],1);
        w.trim({0,4000});
        QCOMPARE(w.status()["video"],settings["video"]);
        const auto cover=tmp.filePath("new.png");
        QVERIFY(moviefixture::draw(1).save(cover));
        w.replaceCover(cover);
        QCOMPARE(w.status()["preview"],"preview.png");
        w.removeCover();
        QVERIFY(w.status()["preview"].toString().isEmpty());
        w.undo();
        QCOMPARE(w.cover(),moviefixture::draw(1).convertToFormat(w.cover().format()));
        const auto other=tmp.filePath("replacement.mp4");
        QVERIFY(moviefixture::write(other));
        w.replaceVideo(other);
        QCOMPARE(w.status()["video"].toObject()["audioTracks"],0);
        w.undo();
        QCOMPARE(w.status()["video"],settings["video"]);
        w.redo();
        w.saveAs(tmp.filePath("changed"));
        QCOMPARE(read(tmp.filePath("changed/clips/海 边.mp4")),read(other));
        QCOMPARE(read(tmp.filePath("changed/preview.png")),read(cover));
        QVERIFY(!QFileInfo::exists(tmp.filePath("changed/images/icon.jpg")));
        QCOMPARE(read(input),bytes);
    }

    void directMovieAndFailures()
    {
        QTemporaryDir tmp;
        QVERIFY(moviefixture::write(tmp.filePath("movie.mp4")));
        Wallpaper w(tmp.filePath("movie.mp4"));
        QVERIFY(w.dirty() && !w.status()["canUndo"].toBool());
        QCOMPARE(w.status()["title"],"movie");
        QCOMPARE(w.controls()["schemecolor"].toObject()["text"],"ui_browse_properties_scheme_color");
        QCOMPARE(w.metadata()["version"],1);
        w.saveAs(tmp.filePath("output"));
        Wallpaper again(tmp.filePath("output"));
        QCOMPARE(w.controls(),again.controls());
        auto store=[&](const QByteArray &raw) {
            QFile f(tmp.filePath("project.json"));
            QVERIFY(f.open(QIODevice::WriteOnly|QIODevice::Truncate));
            QCOMPARE(f.write(raw),raw.size());
        };
        auto open=[&]{Wallpaper probe(tmp.path());};
        store(R"({"type":"video","file":"movie.mp4","f\u0069le":"movie.mp4"})");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,open());
        store(R"({"type":"video","file":"movie.mp4","general":{"test":true,"test":false}})");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,open());
        for (auto bad : {"../out.mp4","C:/outside.mp4","//server/media.mp4","AUX.mp4","wrong.txt","video.mp4:alt"}) {
            store("{\"type\":\"video\",\"file\":\""+QByteArray(bad)+"\"}");
            QVERIFY_THROWS_EXCEPTION(pkg::Error,open());
        }
        QTemporaryDir outputs;
        store(R"({"type":"video","file":"movie.mp4","preview":"broken.jpg"})");
        pkg::writeNewFile(tmp.filePath("broken.jpg"),"invalid");
        Wallpaper invalid(tmp.path());
        QVERIFY(invalid.status().contains("previewError"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,invalid.saveAs(outputs.filePath("bad-cover")));
        store(R"({"type":"video","file":"movie.mp4","preview":"sub/missing.jpg"})");
        Wallpaper fix(tmp.path());
        QVERIFY(fix.status().contains("previewError"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,fix.saveAs(outputs.filePath("bad")));
        QVERIFY(!QFileInfo::exists(outputs.filePath("bad")));
        fix.removeCover();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,fix.saveAs(tmp.filePath("nested")));
        fix.saveAs(outputs.filePath("fixed"));
        QVERIFY(Wallpaper(outputs.filePath("fixed")).metadata()["general"].toObject()["properties"].isObject());
    }

    void webProject()
    {
        QTemporaryDir tmp;
        QDir root(tmp.filePath("工作副本"));
        QVERIFY(root.mkpath("css"));
        QVERIFY(root.mkpath("data"));
        QVERIFY(root.mkpath(".local"));
        const auto original=QByteArray(R"({"type":"web","title":"潮汐","file":"index.html",
            "extra": [1.230E-4,{"script":"stay"}],"workshopid":"old"})");
        const QByteArray css=QByteArray::fromHex("efbbbf")+QByteArray("/* 早晨 */\r\nbody { color: #abc; }\n/* λ */\r\n");
        const auto script=QByteArray("window.start = 'Morning';\n");
        pkg::writeNewFile(root.filePath("project.json"),original);
        pkg::writeNewFile(root.filePath("index.html"),R"(<link href="css/main.css"><script src="run.js"></script>)");
        pkg::writeNewFile(root.filePath("css/main.css"),css);
        pkg::writeNewFile(root.filePath("run.js"),script);
        pkg::writeNewFile(root.filePath("data/a.bin"),QByteArray::fromHex("00010203"));
        pkg::writeNewFile(root.filePath(".local/ignore.js"),"private");
        pkg::writeNewFile(root.filePath("ignore.pem"),"private");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,Wallpaper(root.path(),"video"));
        Wallpaper w(root.path(),"web");
        QVERIFY(w.isWeb());
        QVERIFY(!w.dirty());
        QCOMPARE(w.status()["omitted"],2);
        QCOMPARE(w.webFiles()["files"].toArray().size(),4);
        const auto page=w.webPage("css/main.css");
        QCOMPARE(page["lineEnding"],"CRLF");
        QVERIFY(page["bom"].toBool() && page["mixed"].toBool());
        auto text=page["text"].toString();
        QVERIFY(!text.contains('\r'));
        const auto hash=page["sha256"].toString();
        text.replace("#abc","#cba");
        w.editWeb("css/main.css",hash,0,page["length"].toInt(),text);
        QVERIFY(w.dirty());
        const auto after=w.webFiles();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.editWeb("css/main.css",hash,0,0,"/* stale */"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.removeWeb("css/main.css",hash));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.setEntry("css/main.css"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.webPage("data/a.bin"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.addWeb("css/Main.css","another"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.addWeb("project.json","{}"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.addWeb("fold/../remote.js","a"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.addWeb(".keys/names.js","a"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.addWeb("dir/CON.js","a"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.replaceVideo("bad.mp4"));
        QCOMPARE(w.webFiles(),after);
        w.undo();
        QVERIFY(!w.dirty());
        QCOMPARE(w.webPage("css/main.css"),page);
        w.redo();
        w.update({{"title","Morning"}});
        w.addWeb("页/开始.html","<!doctype html><title>Start</title>");
        w.setEntry("页/开始.html");
        QCOMPARE(w.status()["file"],"页/开始.html");
        const auto landing=w.webPage("页/开始.html")["sha256"].toString();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.removeWeb("页/开始.html",landing));
        w.undo();
        w.removeWeb("页/开始.html",landing);
        QCOMPARE(w.status()["resources"],4);
        w.undo();
        w.setEntry("页/开始.html");
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.saveAs(root.filePath("child")));
        const auto saved=tmp.filePath("saved");
        QCOMPARE(w.saveAs(saved)["files"],6);
        Wallpaper result(saved,"web");
        QCOMPARE(result.metadata()["title"],"Morning");
        QVERIFY(!result.metadata().contains("workshopid"));
        QVERIFY(read(saved+"/project.json").contains(R"("extra": [1.230E-4,{"script":"stay"}])"));
        QCOMPARE(read(saved+"/css/main.css"),QByteArray(css).replace("#abc","#cba"));
        QCOMPARE(read(saved+"/run.js"),script);
        QCOMPARE(read(root.filePath("project.json")),original);
        QCOMPARE(read(root.filePath("css/main.css")),css);
        QVERIFY(!QFile::exists(saved+"/.local/ignore.js"));
        QVERIFY(!QFile::exists(saved+"/ignore.pem"));
        QCOMPARE(result.webPage("css/main.css")["text"],text);
    }

    void webAnalysis()
    {
        Wallpaper w(Wallpaper::NewWeb{"工作区"});
        QCOMPARE(w.webCheck()["counts"].toObject()["local"],2);
        w.addWeb("start.html","<!doctype html>\n"
                "<html><head><base href=\"pages/\">\n"
                "<link rel=\"stylesheet\" href=\"../css/layout.css?v=2\">\n"
                "<style>.wall { background:url('paper%20A.png') }</style>\n"
                "<script type=\"module\" src=\"../js/app.js\"></script></head>\n"
                "<body><!-- <img src=\"ghost.png\"> -->\n"
                "<img src=\"case.png\"><a href=\"#Hi\">🌕</a>\n"
                "<img src=\"missing.svg\"><img src=\"https://example.org/location?token=do-not-echo\">\n"
                "<img src=\"data:image/png;base64,SECRET\"><script>fetch(\"data.json\")</script>\n"
                "</body></html>");
        w.addWeb("css/layout.css","@import \"colors.css\";\n"
                "/* url(ghost.png) */\n"
                "body { background: url(\"../pages/paper%20A.png#image\") }");
        w.addWeb("css/colors.css","body { color: red; }");
        w.addWeb("pages/paper A.png","image");
        w.addWeb("pages/Case.png","image");
        w.addWeb("pages/data.json","42");
        w.addWeb("js/app.js","import {start} from './part.js';\n"
                "const data = new URL('../pages/data.json',import.meta.url);\n"
                "im.src = '/frame/' + k;\n"
                "const element = fetch(\"data.json\");\n"
                "start(); // fetch('ignored')\n"
                "");
        w.addWeb("js/part.js","export function start() {}");
        w.setEntry("start.html");
        const auto report=w.webCheck();
        const auto counts=report["counts"].toObject();
        const auto encoded=QJsonDocument(report).toJson(QJsonDocument::Compact);
        QVERIFY2(!report["syntaxErrors"].toInt() && counts["local"]==9,encoded.constData());
        for (const auto *name : {"base","fragment","missing","case","external","embedded","runtime"})
            QVERIFY2(counts[name]==1,encoded.constData());
        QCOMPARE(report["blocked"],0);
        QVERIFY(!encoded.contains("do-not-echo") && !encoded.contains("SECRET"));
        QVERIFY(!encoded.contains("ghost.png") && !encoded.contains("ignored"));
        QVERIFY(report["notStaticallyLinked"].toArray().contains("style.css"));
        w.addWeb("js/part.js","fetch('%2e%2e/private'); fetch('bad%XX'); fetch('file:///secret')",
                 w.webPage("js/part.js")["sha256"].toString());
        // fetch() uses the base of the HTML document, so one parent stays inside.
        QCOMPARE(w.webCheck()["blocked"],2);
        w.addWeb("js/part.js","fetch('%2e%2e/%2E%2E/secret');",w.webPage("js/part.js")["sha256"].toString());
        QCOMPARE(w.webCheck()["blocked"],1);
        QTemporaryDir folder;
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.previewProject(folder.filePath("preview")));
        QVERIFY(!QFileInfo::exists(folder.filePath("preview")));
        w.undo();
        w.undo();
        QCOMPARE(w.webCheck(),report);
        w.previewProject(folder.filePath("preview"));
        QCOMPARE(read(folder.filePath("preview/pages/data.json")),"42");
        const auto source=QString::fromUtf8("<p>🌕</p>\n<script>const x = ;</script>");
        const auto syntax=web::analyze("html",source,true);
        const auto issues=syntax["diagnostics"].toArray();
        QVERIFY(!issues.isEmpty());
        QCOMPARE(issues.first().toObject()["line"],2);
        QVERIFY(issues.first().toObject()["start"].toInt()>=source.indexOf("const"));
        QVERIFY(!syntax["tokens"].toArray().isEmpty());
        QVERIFY(web::analyze("json","false",false)["diagnostics"].toArray().isEmpty());
        QVERIFY(!web::analyze("json","",false)["diagnostics"].toArray().isEmpty());
        QVERIFY(!web::analyze("json","1,2",false)["diagnostics"].toArray().isEmpty());
        QVERIFY_THROWS_EXCEPTION(pkg::Error,web::analyze("python","print()",false));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,web::analyze("css",QString(web::MaxSyntax+1,'x'),false));
    }

    void movieRecovery()
    {
        using Store=scene::Recovery;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Store video({},Store::Kind::Video),web({},Store::Kind::Web),scene,other({},Store::Kind::Video);
        for (auto *store : {&video,&web,&scene,&other}) store->configure(dir.path(),0);
        const auto path=dir.filePath("晨光.mp4");
        QVERIFY(moviefixture::write(path,2));
        const auto raw=read(path);
        auto original=std::make_unique<Wallpaper>(path);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,original->attach(scene));
        original->attach(video,path);
        QCOMPARE(video.recent().size(),1);
        QCOMPARE(web.recent().size(),0);
        const auto first=video.save();
        const auto firstKey=first["key"].toString();
        QVERIFY(first["assetBytes"].toInteger()>raw.size());
        QVERIFY(!first["reused"].toBool());
        QCOMPARE(video.list().size(),1);
        QVERIFY(scene.list().isEmpty() && web.list().isEmpty());
        QVERIFY_THROWS_EXCEPTION(pkg::Error,Wallpaper::restore(web,firstKey));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,Wallpaper::restore(other,firstKey));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,other.remove(firstKey));
        original->trim({1000,3000,Range::Silent});
        const auto trimmed=video.save();
        QVERIFY(!trimmed["reused"].toBool());
        original->update({{"title","丢失来源后的工程"}});
        const auto checkpoint=video.save();
        const auto key=checkpoint["key"].toString();
        QCOMPARE(checkpoint["assetSha256"],trimmed["assetSha256"]);
        QVERIFY(checkpoint["reused"].toBool());
        video.remove(trimmed["key"].toString());
        const auto state=original->status();
        QCOMPARE(state["undoCount"],2);
        QVERIFY(!video.status()["pending"].toBool());
        original.reset();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,video.save());
        video.finish();
        QVERIFY(QFile::rename(path,dir.filePath("moved.mp4")));
        QVERIFY(!other.recent().first().toObject()["available"].toBool());
        QCOMPARE(Wallpaper::verify(other,key)["verified"],true);
        auto copy=Wallpaper::restore(other,key);
        QVERIFY(copy->dirty());
        QCOMPARE(copy->status()["undoCount"],0);
        for (const auto *name : {"file","title","range","source","video","properties"})
            QCOMPARE(copy->status().value(name),state.value(name));
        QVERIFY(qAbs(xPosition(copy->frame(0))-98)<1);
        QVERIFY(qAbs(xPosition(copy->frame(0,true))-48)<1);
        copy->trim({2000,4000,1});
        QCOMPARE(copy->status()["video"].toObject()["audioTracks"],1);
        copy->undo();
        QCOMPARE(copy->status()["video"],state["video"]);
        copy->redo();
        QCOMPARE(copy->status()["video"].toObject()["audioTracks"],1);
        copy->trim({0,4000,Range::All});
        copy->saveAs(dir.filePath("recovered"));
        QCOMPARE(read(dir.filePath("recovered/晨光.mp4")),raw);
        auto untrimmed=Wallpaper::restore(other,firstKey);
        QCOMPARE(untrimmed->status()["video"],state["source"]);
        other.remove(firstKey);
        other.remove(key);
        QVERIFY(other.list().isEmpty());
    }

    void webRecovery()
    {
        using Store=scene::Recovery;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Store web({},Store::Kind::Web);
        web.configure(dir.path(),0);
        const auto input=dir.filePath("网页");
        QDir root(input);
        QVERIFY(root.mkpath("assets"));
        const auto descriptor=QByteArray::fromHex("efbbbf")+
            QByteArray("{\"title\":\"初始\", \"type\":\"web\", \"file\":\"index.html\","
                       "\"preview\":\"missing.png\",\"extra\": [ 1.000e02 ] }");
        pkg::writeNewFile(root.filePath("project.json"),descriptor);
        pkg::writeNewFile(root.filePath("index.html"),"<script src=\"assets/app.js\"></script>");
        pkg::writeNewFile(root.filePath("assets/app.js"),"let x = 0;\r\n");
        pkg::writeNewFile(root.filePath("skip.xyz"),"unrelated");
        Wallpaper w(input,"web");
        w.attach(web,input);
        const auto index=w.webPage("assets/app.js");
        w.editWeb("assets/app.js",index["sha256"].toString(),8,1,"5");
        w.addWeb("data.bin",QByteArray::fromHex("00efbbbf00fe"));
        const auto first=web.save();
        w.update({{"title","随后修改"}});
        QVERIFY(web.status()["pending"].toBool());
        const auto second=web.save();
        QVERIFY(second["reused"].toBool());
        QCOMPARE(first["assetSha256"],second["assetSha256"]);
        w.addWeb("blank.html","<p>🌕</p>");
        w.setEntry("blank.html");
        const auto third=web.save();
        QVERIFY(!third["reused"].toBool());
        web.finish();
        QVERIFY(QDir(dir.path()).rename("网页","原工程移动"));
        const auto id=first["key"].toString();
        auto back=Wallpaper::restore(web,id);
        QCOMPARE(back->status()["file"],"index.html");
        QCOMPARE(back->webFiles()["omitted"],1);
        QVERIFY(back->status().contains("previewError"));
        QCOMPARE(back->webPage("assets/app.js")["text"],"let x = 5;\n");
        QCOMPARE(back->webCheck()["counts"].toObject()["local"],1);
        back->removeCover();
        back->saveAs(dir.filePath("saved"));
        QCOMPARE(read(dir.filePath("saved/assets/app.js")),"let x = 5;\r\n");
        QCOMPARE(read(dir.filePath("saved/data.bin")),QByteArray::fromHex("00efbbbf00fe"));
        QVERIFY(read(dir.filePath("saved/project.json")).contains("[ 1.000e02 ]"));
        QVERIFY(!QFileInfo::exists(dir.filePath("saved/skip.xyz")));
        const auto tail=third["key"].toString();
        auto last=Wallpaper::restore(web,tail);
        QCOMPARE(last->status()["file"],"blank.html");
        QCOMPARE(last->status()["title"],"随后修改");
        const QDir store(dir.filePath(Store::folder(web.kind())+"/"+tail.left(32)));
        auto payloads=store.entryList({"*.assets"},QDir::Files);
        QCOMPARE(payloads.size(),2);
        for (const auto &file : payloads) {
            QFile f(store.filePath(file));
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.seek(f.size()-1));
            const auto lastByte=f.read(1);
            QVERIFY(f.seek(f.size()-1));
            QCOMPARE(f.write(QByteArray(1,char(lastByte[0]^0x11))),1);
        }
        QVERIFY_THROWS_EXCEPTION(pkg::Error,Wallpaper::restore(web,tail));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,Wallpaper::verify(web,id));
        QCOMPARE(last->status()["file"],"blank.html");
    }

    void webPages()
    {
        Wallpaper w(Wallpaper::NewWeb{"新网页"});
        QVERIFY(w.dirty());
        QCOMPARE(w.status()["resources"],3);
        QCOMPARE(w.status()["file"],"index.html");
        const auto large=QByteArray(65535,'a')+QByteArray("🌙")+QByteArray(6100000,'b')+"\r\n";
        w.addWeb("images/assets.js",large);
        auto first=w.webPage("images/assets.js");
        QCOMPARE(first["length"],65535);
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.webPage("images/assets.js",65536,2));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.webPage("images/assets.js",65535,1));
        const auto two=w.webPage("images/assets.js",65535,2);
        QCOMPARE(two["text"],"🌙");
        const auto hash=first["sha256"].toString();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.editWeb("images/assets.js",hash,65535,1,"x"));
        w.editWeb("images/assets.js",hash,65535,2,"🌕");
        QCOMPARE(w.webPage("images/assets.js",65535,2)["text"],"🌕");
        w.undo();
        QCOMPARE(w.webPage("images/assets.js")["sha256"],hash);
        w.redo();
        w.addWeb("invalid.css",QByteArray::fromHex("fffe61"));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,w.webPage("invalid.css"));
        QTemporaryDir tmp;
        const auto target=tmp.filePath("saved");
        w.saveAs(target);
        QCOMPARE(read(target+"/images/assets.js"),QByteArray(large).replace("🌙","🌕"));
        QCOMPARE(read(target+"/invalid.css"),QByteArray::fromHex("fffe61"));
        QVERIFY(!w.dirty());
    }

    void clip()
    {
        QTemporaryDir tmp;
        const auto path=tmp.filePath("潮汐 02.mp4");
        QVERIFY(moviefixture::write(path,2));
        const auto m=Movie::read(path);
        QCOMPARE(m->durationMs,4000);
        QCOMPARE(m->samples,100);
        QCOMPARE(m->input.size,QSize(320,180));
        QCOMPARE(m->audioTracks,2);
        QCOMPARE(m->videoTracks,1);
        QCOMPARE(m->otherTracks,0);
        QCOMPARE(m->digest,QCryptographicHash::hash(read(path),QCryptographicHash::Sha256));
        QVERIFY(QFile::rename(path,tmp.filePath("original.mp4")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->frame(4000));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({0,4001}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({-1,4000}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({2000,1000}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({0,4000,2}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({0,4000,-3}));
        auto cancel=[](int){return false;};
        QVERIFY_THROWS_EXCEPTION(pkg::Error,m->cut({500,1500},cancel));
        int percent=0;
        auto slice=m->cut({1000,3000,1},[&](int p){percent=p;return true;});
        QCOMPARE(percent,100);
        QCOMPARE(slice->audioTracks,1);
        QCOMPARE(slice->samples,50);
        QCOMPARE(slice->durationMs,2000);
        QVERIFY(qAbs(xPosition(slice->frame(0))-98)<1.0);
        QVERIFY(qAbs(xPosition(slice->frame(1000))-148)<1.0);
        int seek=-1;
        QVERIFY(qAbs(xPosition(slice->frame(1999,&seek))-196)<1.0);
        QVERIFY(seek>=1959 && seek<2000);
        const auto quiet=m->cut({0,4000,Range::Silent});
        QCOMPARE(quiet->audioTracks,0);
        QCOMPARE(quiet->samples,100);
        QCOMPARE(quiet->frame(1000),m->frame(1000));
        const auto both=m->cut({120,1120});
        QCOMPARE(both->audioTracks,2);
        QCOMPARE(both->durationMs,1000);
        QVERIFY(qAbs(xPosition(both->frame(0))-54)<1.0);
        pkg::writeNewStream(path,[&](QIODevice &out){m->write(out);});
        QCOMPARE(read(path),read(tmp.filePath("original.mp4")));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,pkg::writeNewStream(path,[&](QIODevice &out){m->write(out);}));
    }
};

QTEST_GUILESS_MAIN(StandaloneTest)
#include "tst_standalone.moc"
