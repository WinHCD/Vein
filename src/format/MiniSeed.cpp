#include "format/MiniSeed.h"

#include "core/TimeUtil.h"
#include "format/Steim.h"

#include <QtEndian>

#include <cstring>

namespace sw {

namespace {

inline quint8 u8(const QByteArray &d, int o) { return quint8(d.at(o)); }
inline quint16 u16(const QByteArray &d, int o)
{
    return qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(d.constData() + o));
}
inline qint16 s16(const QByteArray &d, int o)
{
    return qFromBigEndian<qint16>(reinterpret_cast<const uchar *>(d.constData() + o));
}
inline qint32 s32(const QByteArray &d, int o)
{
    return qFromBigEndian<qint32>(reinterpret_cast<const uchar *>(d.constData() + o));
}
inline quint32 u32(const QByteArray &d, int o)
{
    return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(d.constData() + o));
}

QString fieldText(const QByteArray &data, int offset, int length)
{
    return QString::fromLatin1(data.mid(offset, length)).trimmed();
}

double seedSampleRate(qint16 factor, qint16 multiplier)
{
    if (factor > 0 && multiplier > 0)
        return double(factor) * double(multiplier);
    if (factor > 0 && multiplier < 0)
        return -double(factor) / double(multiplier);
    if (factor < 0 && multiplier > 0)
        return -1.0 / (double(factor) * double(multiplier));
    if (factor < 0 && multiplier < 0)
        return 1.0 / (double(factor) * double(multiplier));
    if (factor == 0 && multiplier != 0)
        return qAbs(double(multiplier));
    return 0.0;
}

} // namespace

bool MiniSeedReader::isDataRecord(const QByteArray &data, int offset)
{
    if (data.size() - offset < 48)
        return false;
    const char q = data.at(offset + 6);
    if (q != 'D' && q != 'R' && q != 'Q' && q != 'M')
        return false;
    const int year = u16(data, offset + 20);
    const int doy = u16(data, offset + 22);
    if (year < 1900 || year > 2200 || doy < 1 || doy > 366)
        return false;
    const int hour = u8(data, offset + 24);
    const int minute = u8(data, offset + 25);
    const int second = u8(data, offset + 26);
    if (hour > 23 || minute > 59 || second > 60)
        return false;
    const int dataOffset = u16(data, offset + 44);
    return dataOffset >= 48 || dataOffset == 0;
}

bool MiniSeedReader::parseHeader(const QByteArray &record, SeedHeader &header, QString *error)
{
    if (record.size() < 64) {
        if (error)
            *error = QStringLiteral("record too short");
        return false;
    }
    if (!isDataRecord(record, 0)) {
        if (error)
            *error = QStringLiteral("not a miniSEED data record");
        return false;
    }

    header = SeedHeader();
    header.quality = u8(record, 6);
    header.id.network = fieldText(record, 18, 2);
    header.id.station = fieldText(record, 8, 5);
    header.id.location = fieldText(record, 13, 2);
    header.id.channel = fieldText(record, 15, 3);

    const int year = u16(record, 20);
    const int doy = u16(record, 22);
    const int hour = u8(record, 24);
    const int minute = u8(record, 25);
    const int second = u8(record, 26);
    const int frac = u16(record, 28);       // 0.0001 s
    header.startMs = TimeUtil::toMs(year, doy, hour, minute, second, frac);

    header.sampleCount = u16(record, 30);
    header.sampleRate = seedSampleRate(s16(record, 32), s16(record, 34));

    const qint32 timeCorrection = s32(record, 40);  // 0.0001 s
    header.startMs += qint64(timeCorrection) / 10;

    header.dataOffset = u16(record, 44);
    const int blocketteCount = u8(record, 39);
    int blocketteOffset = u16(record, 46);

    header.recordLength = 0;
    for (int i = 0; i < blocketteCount; ++i) {
        if (blocketteOffset <= 0 || blocketteOffset + 4 > record.size())
            break;
        const int type = u16(record, blocketteOffset);
        const int next = u16(record, blocketteOffset + 2);
        if (type == 1000 && blocketteOffset + 8 <= record.size()) {
            header.encoding = u8(record, blocketteOffset + 4);
            header.bigEndian = u8(record, blocketteOffset + 5) == 1;
            const int exp = u8(record, blocketteOffset + 6);
            if (exp >= 6 && exp <= 20)
                header.recordLength = 1 << exp;
        } else if (type == 1001 && blocketteOffset + 8 <= record.size()) {
            header.microSeconds = u8(record, blocketteOffset + 5);
            header.startMs += header.microSeconds / 1000;
        } else if (type == 100 && blocketteOffset + 8 <= record.size()) {
            const qint32 bits = qint32(u32(record, blocketteOffset + 4));
            float rate = 0.0f;
            std::memcpy(&rate, &bits, sizeof(float));
            if (rate > 0.0f)
                header.sampleRate = double(rate);
        }
        if (next <= 0 || next == blocketteOffset)
            break;
        blocketteOffset = next;
    }

    if (header.recordLength == 0)
        header.recordLength = record.size() >= 4096 ? 4096 : 512;
    if (header.recordLength > record.size())
        header.recordLength = record.size();

    if (header.dataOffset < 48 || header.dataOffset >= header.recordLength)
        header.dataOffset = 0;

    if (header.sampleRate <= 0.0) {
        if (error)
            *error = QStringLiteral("invalid sample rate");
        return false;
    }
    return true;
}

QVector<float> MiniSeedReader::decodeSamples(const QByteArray &record, const SeedHeader &header)
{
    QVector<float> out;
    if (header.dataOffset <= 0 || header.sampleCount <= 0)
        return out;
    if (header.dataOffset > record.size())
        return out;

    const int available = record.size() - header.dataOffset;
    int count = header.sampleCount;

    switch (header.encoding) {
    case 1: { // int16
        count = qMin(count, available / 2);
        out.reserve(count);
        for (int i = 0; i < count; ++i)
            out.append(float(s16(record, header.dataOffset + i * 2)));
        break;
    }
    case 3: { // int32
        count = qMin(count, available / 4);
        out.reserve(count);
        for (int i = 0; i < count; ++i)
            out.append(float(s32(record, header.dataOffset + i * 4)));
        break;
    }
    case 4: { // float32
        count = qMin(count, available / 4);
        out.reserve(count);
        for (int i = 0; i < count; ++i) {
            const qint32 bits = s32(record, header.dataOffset + i * 4);
            float v = 0.0f;
            std::memcpy(&v, &bits, sizeof(float));
            out.append(v);
        }
        break;
    }
    case 5: { // float64
        count = qMin(count, available / 8);
        out.reserve(count);
        for (int i = 0; i < count; ++i) {
            const qint64 bits = qFromBigEndian<qint64>(
                reinterpret_cast<const uchar *>(record.constData() + header.dataOffset + i * 8));
            double v = 0.0;
            std::memcpy(&v, &bits, sizeof(double));
            out.append(float(v));
        }
        break;
    }
    case 10:
        out.reserve(count);
        decodeSteim1(record, header.dataOffset, available, count, out);
        break;
    case 11:
        out.reserve(count);
        decodeSteim2(record, header.dataOffset, available, count, out);
        break;
    default:
        break;
    }

    if (count > 0 && out.size() > count)
        out.resize(count);
    return out;
}

QVector<SampleBlock> MiniSeedReader::parseRecords(const QByteArray &data, int *consumed,
                                                  QString *error)
{
    QVector<SampleBlock> blocks;
    int offset = 0;

    while (data.size() - offset >= 64) {
        if (!isDataRecord(data, offset)) {
            // 失步：向前搜索下一条记录头
            int scan = offset + 1;
            const int limit = qMin(data.size() - 64, offset + 65536);
            while (scan < limit && !isDataRecord(data, scan))
                ++scan;
            if (scan >= limit) {
                offset = data.size();
                break;
            }
            offset = scan;
            continue;
        }

        const QByteArray record = data.mid(offset, qMin(data.size() - offset, 65536));
        SeedHeader header;
        QString headerError;
        if (!parseHeader(record, header, &headerError)) {
            ++offset;
            continue;
        }

        if (data.size() - offset < header.recordLength)
            break;

        const QByteArray full = data.mid(offset, header.recordLength);
        header.dataOffset = qMin(header.dataOffset, full.size());

        SampleBlock block;
        block.id = header.id;
        block.startMs = header.startMs;
        block.sampleRate = header.sampleRate;
        block.samples = decodeSamples(full, header);
        if (!block.samples.isEmpty())
            blocks.append(block);

        offset += header.recordLength;
    }

    if (consumed)
        *consumed = offset;
    Q_UNUSED(error)
    return blocks;
}

QVector<SampleBlock> MiniSeedStream::feed(const QByteArray &chunk)
{
    m_buffer.append(chunk);
    QVector<SampleBlock> blocks;

    while (m_buffer.size() >= 64) {
        if (!MiniSeedReader::isDataRecord(m_buffer, 0)) {
            // 丢弃 1 字节重新同步（同时避免缓存无限增长）
            m_buffer.remove(0, 1);
            if (m_buffer.size() > 4 * 1024 * 1024)
                m_buffer.clear();
            continue;
        }

        const QByteArray probe = m_buffer.left(qMin(m_buffer.size(), 65536));
        SeedHeader header;
        if (!MiniSeedReader::parseHeader(probe, header)) {
            m_buffer.remove(0, 1);
            continue;
        }
        if (m_buffer.size() < header.recordLength)
            break;

        const QByteArray record = m_buffer.left(header.recordLength);
        header.dataOffset = qMin(header.dataOffset, record.size());

        SampleBlock block;
        block.id = header.id;
        block.startMs = header.startMs;
        block.sampleRate = header.sampleRate;
        block.samples = MiniSeedReader::decodeSamples(record, header);
        if (!block.samples.isEmpty())
            blocks.append(block);

        m_buffer.remove(0, header.recordLength);
    }

    return blocks;
}

} // namespace sw
