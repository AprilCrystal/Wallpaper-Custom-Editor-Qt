// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QMatrix4x4>
#include <QStringList>
#include <array>

namespace wpe::scene::rig {
using Values=std::array<float,9>;

struct Vertex {
    QVector3D point;
    QVector2D uv;
    std::array<int,4> bones{};
    std::array<float,4> weights{};
};

struct Bone {
    QString name;
    int parent=-1;
    int matrix=0; // Byte offset of a column-major parent-relative bind.
    quint32 type=0;
    bool simulation=false;
};

struct Clip {
    int id=0;
    QString name, mode;
    int modeOffset=0, fpsOffset=0, length=0;
    QList<int> tracks; // One offset per bone. Samples include frame length.
    int events=0;
    bool blendCurves=false, scalarCurves=false;
};

struct Pose {
    QList<QMatrix4x4> joints, skin;
    QVector3D deform(const Vertex &vertex) const;
};

// The source stays intact. Only offsets explicitly understood by this reader
// can be edited. File-relative section ends are updated if a mode changes size.
struct Model {
    static constexpr int MaxBytes=64*1024*1024;
    QByteArray bytes;
    QString material;
    int version=0, vertexStart=0, stride=0, count=0, parts=0, attachments=0;
    QList<quint16> indices;
    QList<Bone> bones;
    QList<Clip> clips;
    QStringList masks, sections;
    QList<int> endFields;
    bool secondUv=false;

    static Model read(const QByteArray &data);
    Vertex vertex(int index) const;
    QMatrix4x4 bind(int bone) const;
    const Clip &clip(int id) const;
    float fps(const Clip &motion) const;
    Values sample(const Clip &motion,int bone,int frame) const;
    Pose pose(int clipId=-1,int frame=0) const;
    void setMaterial(const QString &path);
    void moveVertex(int index,float x,float y);
    void assign(int index,const std::array<int,4> &bones,const std::array<float,4> &weights);
    void moveBind(int bone,float x,float y,bool follow);
    void setSample(const Clip &motion,int bone,int frame,const Values &values);
    void setFps(const Clip &motion,float fps);
    void setModes(const QMap<int,QString> &modes);
};
} // namespace wpe::scene::rig
