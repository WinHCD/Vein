#include "format/Sac.h"

#include "core/TimeUtil.h"

#include <QtEndian>

#include <cstring>

namespace sw {

namespace {

float readFloat(const QByteArray &d, int offset, bool bigEndian)
{
    const uchar *p = reinterpret_cast<const uchar *>(d.constData() + offset);
    const quint32 bits = bigEndian ? qFromBigEndian<quint32>(p) : qFromLittleEndian<quint32>(p);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(float));
    return v;
}

qint32 readInt(const QByteArray &d, int offset, bool bigEndian)
{
    const uchar *p = reinterpret_cast<const uchar *>(d.constData() + offset);
    return bigEndian ? qFromBigEndian<qint32>(p) : qFromLittleEndian<qint32>(p);
}

QString readString(const QByteArray &d, int offset, int length)
{
    QByteArray raw = d.mid(offset, length);
    const int nul = raw.indexOf('\0');
    if (nul >= 0)
        raw.truncate(nul);
    return QString::fromLatin1(raw).trimmed();
}

} // namespace

bool SacReader::isSac(const QByteArray &data)
{
    if (data.size() < 632)
        return false;
    // nvhdr 为头段第 7 个整型字段（偏移 280 + 6*4 = 304），标准值 6
    const qint32 be = readInt(data, 304, true);
    const qint32 le = readInt(data, 304, false);
    return be == 6 || le == 6;
}

QVector<SampleBlock> SacReader::parse(const QByteArray &data, ChannelInfo *info, QString *error)
{
    QVector<SampleBlock> blocks;
    if (!isSac(data)) {
        if (error)
            *error = QStringLiteral("not a SAC file");
        return blocks;
    }

    const bool bigEndian = readInt(data, 304, true) == 6;

    const float delta = readFloat(data, 0, bigEndian);
    const float scale = readFloat(data, 12, bigEndian);
    const float b = readFloat(data, 20, bigEndian);
    const float stla = readFloat(data, 20 * 4, bigEndian);
    const float stlo = readFloat(data, 21 * 4, bigEndian);
    const float stel = readFloat(data, 22 * 4, bigEndian);

    const int nzYear = readInt(data, 280, bigEndian);
    const int nzDay = readInt(data, 284, bigEndian);
    const int nzHour = readInt(data, 288, bigEndian);
    const int nzMin = readInt(data, 292, bigEndian);
    const int nzSec = readInt(data, 296, bigEndian);
    const int nzMsec = readInt(data, 300, bigEndian);
    const int npts = readInt(data, 316, bigEndian);

    if (delta <= 0.0f || npts <= 0) {
        if (error)
            *error = QStringLiteral("invalid SAC header (delta/npts)");
        return blocks;
    }
    if (data.size() < 632 + npts * 4) {
        if (error)
            *error = QStringLiteral("truncated SAC data section");
        return blocks;
    }

    SampleBlock block;
    block.id.station = readString(data, 440, 8);
    block.id.network = readString(data, 608, 8);
    block.id.channel = readString(data, 600, 8);
    block.id.location = QString();

    qint64 startMs = TimeUtil::toMs(nzYear, nzDay, nzHour, nzMin, nzSec, nzMsec / 100);
    startMs += qint64(double(b) * 1000.0);
    block.startMs = startMs;
    block.sampleRate = double(delta) > 0.0 ? 1.0 / double(delta) : 0.0;
    block.samples.reserve(npts);

    const float factor = (scale != 0.0f && scale != 1.0f) ? scale : 1.0f;
    for (int i = 0; i < npts; ++i) {
        const float v = readFloat(data, 632 + i * 4, bigEndian);
        block.samples.append(v * factor);
    }

    if (info) {
        *info = ChannelInfo();
        info->id = block.id;
        info->sampleRate = block.sampleRate;
        info->startMs = block.startMs;
        info->endMs = block.endMs();
        info->latitude = stla;
        info->longitude = stlo;
        info->elevation = stel;
        info->sensorDescription = readString(data, 464, 8);
        info->scaleFactor = scale != 0.0f ? double(scale) : 0.0;
        info->responseSummary = QStringLiteral("SAC 格式 (delta=%1s)").arg(double(delta));
        info->hasStationMeta = true;
    }

    blocks.append(block);
    return blocks;
}

} // namespace sw
