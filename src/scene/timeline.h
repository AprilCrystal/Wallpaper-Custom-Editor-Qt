// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <optional>

namespace wpe::scene::timeline {
// Times in a saved channel are integer frame positions. In particular, the
// endpoint at length is a real position unless a continuous loop owns it.
constexpr int MaxLength=1000000, MaxFps=240, MaxKeys=32768, MaxSteps=4096;
constexpr double MaxValue=1e9;
using Slot=QPair<qint64,QString>;

QString channel(int index);
QString interpolation(const QJsonObject &key);
QJsonArray components(const QJsonValue &base);
QJsonObject option(const QJsonObject &animation);
QJsonArray effectiveKeys(const QJsonObject &animation,int axis);
double evaluate(const QJsonArray &keys,double frame);
// Shared by property animations and external camera-path channels.
QJsonObject upsertKey(const QJsonObject &old,const QJsonObject &changes,int frame);
void validateCurve(const QJsonObject &animation,int count);
QJsonObject sample(const QJsonObject &description,double frame);

class Draft {
public:
    explicit Draft(const QJsonObject &scene);
    QJsonObject layer(qint64 id) const;
    QJsonArray targets(qint64 id,bool animatedOnly=false) const;
    QJsonObject list(std::optional<qint64> id={}) const;
    QJsonObject describe(const Slot &slot) const;
    QJsonObject animation(const Slot &slot) const;
    Slot root(const Slot &slot) const { return group(slot).first(); }
    const QMap<Slot,QJsonObject> &changes() const { return m_edits; }
    // Applies the complete batch to a cheap copy. No observable changes on error.
    void apply(const QJsonArray &steps);
private:
    void step(const QJsonObject &command);
    void put(const Slot &slot,const QJsonObject &value);
    QList<Slot> group(const Slot &slot) const;
    QMap<qint64,QJsonObject> m_layers;
    QMap<Slot,QJsonObject> m_edits;
};
} // namespace wpe::scene::timeline
