// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

namespace {
const QByteArray Scene = R"json({
  "general":{"zoom":1.0}, "camera":{}, "version":5,
  "objects":[
    {"id":9, "parent":4, "name":"子层", "unknown":{"x":"\"}[]","a/b~":5},
     "origin":"-1 2 3", "visible":{"value":true, "user":{"name":"flag","condition":"v"}, "script":"keep", "scriptproperties":{"a":1}, "animation":{"f":2}},
     "effects":[{"visible":{"user":"absent","value":true}}]},
    {"id":4, "name":"root", "text":"old", "scale":"1 1 1"},
    {"id":12,"parent":4,"name":"child2","alpha":0.8}
  ]
})json";

void put(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}

struct Sample {
    QTemporaryDir tmp;
    QString pkg = tmp.filePath("source.pkg");
    QString project = tmp.filePath("project.json");
    explicit Sample(const QByteArray &raw = Scene, bool metadata = true)
    {
        QDir(tmp.path()).mkdir("files");
        put(tmp.filePath("files/scene.json"), raw);
        put(tmp.filePath("files/keep.bin"), QByteArray("\0X", 2));
        put(tmp.filePath("wpe-package.json"),
            R"({"format":"wpe-pkg-1","version":"PKGV0021","entries":["scene.json","keep.bin"]})");
        if (metadata)
            put(project, R"({"general":{"properties":{"flag":{"type":"bool","value":false}}}})");
        wpe::pkg::pack(tmp.path(), pkg);
    }
};
} // namespace
