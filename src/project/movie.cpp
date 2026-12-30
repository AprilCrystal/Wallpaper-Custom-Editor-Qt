// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "movie.h"
#include "texture/texture.h"
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QtEndian>
#include <limits>

namespace wpe::project {
using pkg::Error;
namespace {
struct Box {
    QByteArray type;
    qint64 data,limit;
};

// Read only the fixed-size timing fields. Do not decode sample tables or
// scan mdat. No offsets inside the MP4 are used outside the containing box.
class Index {
public:
    explicit Index(QFile &f) : file(f) {}
    void inspect(Movie &movie)
    {
        const auto moov=one(children({{},0,file.size()}),"moov");
        const auto index=children(moov);
        const auto header=one(index,"mvhd");
        const auto scale=integer(header,versionOffset(header));
        if (!scale) throw Error("Invalid MP4 time scale");
        for (const auto &box : index) {
            if (box.type!="trak") continue;
            const auto track=children(box);
            const auto media=children(one(track,"mdia"));
            const auto type=bytes(one(media,"hdlr"),8,4);
            if (type=="soun") { ++movie.audioTracks; continue; }
            if (type!="vide") { ++movie.otherTracks; continue; }
            if (++movie.videoTracks>1) continue;
            const auto tkhd=one(track,"tkhd");
            const auto at=versionOffset(tkhd);
            // tkhd is in movie time, including any presentation edit list.
            const auto duration=wide(tkhd,at+8,at==20);
            if (duration && duration<=quint64(std::numeric_limits<int>::max())*scale/1000)
                movie.durationMs=int((duration*1000+scale-1)/scale);
            const auto frames=children(one(children(one(media,"minf")),"stbl"));
            for (const auto &part : frames)
                if (part.type=="stsz" || part.type=="stz2") movie.samples=integer(part,8);
        }
        if (!movie.videoTracks) throw Error("No video track in MP4");
    }
private:
    QFile &file;
    int remaining=100000;
    QByteArray bytes(const Box &box,qint64 offset,int count)
    {
        if (offset<0 || count>box.limit-box.data-offset || !file.seek(box.data+offset))
            throw Error("MP4 timing field outside its box");
        const auto raw=file.read(count);
        if (raw.size()!=count) throw Error("Incomplete MP4 timing field");
        return raw;
    }
    int versionOffset(const Box &header)
    {
        const int version=quint8(bytes(header,0,1)[0]);
        if (version>1) throw Error("Unknown MP4 timing version");
        return version ? 20 : 12;
    }
    quint32 integer(const Box &box,qint64 offset)
    {
        return qFromBigEndian<quint32>(bytes(box,offset,4).constData());
    }
    quint64 wide(const Box &box,qint64 offset,bool large)
    {
        return large ? qFromBigEndian<quint64>(bytes(box,offset,8).constData()) : integer(box,offset);
    }
    static Box one(const QList<Box> &boxes,const QByteArray &type)
    {
        Box found{{},0,0};
        for (const auto &item : boxes) {
            if (item.type!=type) continue;
            if (!found.type.isEmpty()) throw Error("Duplicate MP4 box: "+QString::fromLatin1(type));
            found=item;
        }
        if (found.type.isEmpty()) throw Error("Missing MP4 box: "+QString::fromLatin1(type));
        return found;
    }
    QList<Box> children(const Box &parent)
    {
        QList<Box> boxes;
        for (auto pos=parent.data;pos<parent.limit;) {
            if (--remaining<0) throw Error("Too many MP4 boxes");
            auto offset=pos-parent.data;
            const auto len=integer(parent,offset);
            const auto type=bytes(parent,offset+4,4);
            const auto header=len==1 ? 16u : 8u;
            const auto available=quint64(parent.limit-pos);
            const quint64 size=len==0 ? available : len==1 ? wide(parent,offset+8,true) : len;
            if (size<header || size>available) throw Error("Invalid MP4 box length");
            boxes.append({type,pos+header,pos+qint64(size)});
            pos+=qint64(size);
        }
        return boxes;
    }
};

QByteArray transfer(const QString &path,qint64 length,QIODevice *out)
{
    QFile f(path);
    pkg::openAssetInput(f);
    if (f.size()!=length) throw Error("Private MP4 size changed");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (qint64 pos=0;pos<length;) {
        const auto block=f.read(qMin<qint64>(length-pos,4*1024*1024));
        if (block.isEmpty() || (out && out->write(block)!=block.size()))
            throw Error("Could not transfer MP4 snapshot");
        hash.addData(block);
        pos+=block.size();
    }
    return hash.result();
}
} // namespace

Movie::Ptr Movie::read(const QString &path)
{
    if (!path.endsWith(".mp4",Qt::CaseInsensitive) || QFileInfo(path).isDir())
        throw Error("Select a local MP4 file");
    auto result=std::make_shared<Movie>();
    result->input=VideoInput::read(path);
    Index(*result->input.payload.file).inspect(*result);
    result->digest=transfer(result->input.payload.file->fileName(),result->input.payload.length,nullptr);
    return result;
}

void Movie::validate(Range r) const
{
    if (r.audioTrack<Range::All || r.audioTrack>=audioTracks)
        throw Error("Unknown MP4 audio track");
    if (r.inMs<0 || r.outMs<=r.inMs || r.outMs>durationMs)
        throw Error("Expected 0 <= inMs < outMs <= source duration");
    if (videoTracks!=1 || otherTracks || audioTracks>8)
        throw Error("Editing requires a single video track, up to eight audio tracks and no other streams");
    const auto size=input.size;
    if ((r.inMs || r.outMs!=durationMs) && (size.width()%2 || size.height()%2))
        throw Error("H.264 4:2:0 cutting needs an even width and height");
}

QJsonObject Movie::info() const
{
    return {{"bytes",input.payload.length},{"width",input.size.width()},{"height",input.size.height()},
            {"durationMs",durationMs},{"videoTracks",videoTracks},{"audioTracks",audioTracks},
            {"otherTracks",otherTracks},{"samples",samples},{"sha256",QString::fromLatin1(digest.toHex())}};
}

QImage Movie::frame(int timeMs,int *seekMs) const
{
    if (timeMs<0 || (durationMs>0 ? timeMs>=durationMs : timeMs!=0))
        throw Error("Video seek outside the selected media");
    // Accurate input seeking returns the first displayable frame at or after
    // the target. A seek into the final frame's tail can therefore return EOF.
    const auto path=input.payload.file->fileName();
    if (seekMs) *seekMs=timeMs;
    try { return texture::movieFrame(path,input.size,timeMs); }
    catch (const Error &) {
        if (samples<1 || timeMs==0 || durationMs<1) throw;
        const int interval=int((durationMs+samples-1)/samples);
        if (durationMs-timeMs>interval*2LL) throw;
        const int fallback=qMax(0,timeMs-interval);
        if (seekMs) *seekMs=fallback;
        return texture::movieFrame(path,input.size,fallback);
    }
}

Movie::Ptr Movie::cut(Range r,const Progress &progress) const
{
    validate(r);
    const bool encode=r.inMs || r.outMs!=durationMs;
    QTemporaryDir tmp;
    if (!tmp.isValid()) throw Error(tmp.errorString());
    const auto path=tmp.filePath("trimmed.mp4");
    texture::exportMovie(input.payload.file->fileName(),path,r.inMs,r.outMs,r.audioTrack,encode,progress);
    auto result=read(path);
    validateOutput(*result,r);
    return result;
}

void Movie::validateOutput(const Movie &result,Range r) const
{
    validate(r);
    const int expected=r.audioTrack==Range::All ? audioTracks : r.audioTrack==Range::Silent ? 0 : 1;
    const auto tolerance=samples>0 ? qMax<qint64>(2,(durationMs+samples-1)/samples+2) : 100;
    if (result.videoTracks!=1 || result.audioTracks!=expected || result.input.size!=input.size ||
        result.durationMs<=0 || qAbs(result.durationMs-(r.outMs-r.inMs))>tolerance)
        throw Error("MP4 output does not match the requested tracks, dimensions or duration");
}

std::function<void(QIODevice &)> Movie::writer() const
{
    return [path=input.payload.file->fileName(),length=input.payload.length,hash=digest](QIODevice &out) {
        if (transfer(path,length,&out)!=hash) throw Error("Private MP4 changed before export");
    };
}

void Movie::write(QIODevice &out) const { writer()(out); }
} // namespace wpe::project
