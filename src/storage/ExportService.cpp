#include "storage/ExportService.h"

#include "core/TimeUtil.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

#include <cstring>

namespace sw {

namespace {

constexpr int kRecordLength = 512;
constexpr int kDataOffset = 56;                             // 48 字节固定头 + 8 字节 blockette 1000
constexpr int kSamplesPerRecord = (kRecordLength - kDataOffset) / 4;  // 114

void putU16(QByteArray &data, int offset, quint16 value)
{
    qToBigEndian<quint16>(value, reinterpret_cast<uchar *>(data.data() + offset));
}

void putI32(QByteArray &data, int offset, qint32 value)
{
    qToBigEndian<qint32>(value, reinterpret_cast<uchar *>(data.data() + offset));
}

void putF32(QByteArray &data, int offset, float value)
{
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(float));
    qToBigEndian<quint32>(bits, reinterpret_cast<uchar *>(data.data() + offset));
}

void putText(QByteArray &data, int offset, int length, const QString &text, bool padWithSpace)
{
    const QByteArray raw = text.toLatin1().left(length);
    for (int i = 0; i < length; ++i) {
        data[offset + i] = i < raw.size() ? raw.at(i) : (padWithSpace ? ' ' : '\0');
    }
}

void encodeSampleRate(double rate, qint16 &factor, qint16 &multiplier)
{
    const double rounded = qRound(rate);
    if (qAbs(rate - rounded) < 1e-6 && rounded > 0 && rounded < 32767) {
        factor = qint16(rounded);
        multiplier = 1;
        return;
    }
    factor = -1;
    multiplier = qint16(qBound(1.0, rate, 32767.0));
}

QString safeName(const TraceId &id)
{
    return id.toString().replace(QLatin1Char('.'), QLatin1Char('_'));
}

} // namespace

ExportTrace ExportService::merge(const TraceId &id, double sampleRate,
                                 const QVector<SampleBlock> &blocks, const ChannelInfo &info)
{
    ExportTrace trace;
    trace.id = id;
    trace.sampleRate = sampleRate;
    trace.info = info;
    trace.startMs = blocks.isEmpty() ? 0 : blocks.first().startMs;

    for (const SampleBlock &block : blocks) {
        const double spm = block.sampleRate / 1000.0;
        if (!trace.samples.isEmpty() && block.startMs > trace.startMs) {
            const int expected = int(double(block.startMs - trace.startMs) * spm);
            while (!trace.samples.isEmpty() && trace.samples.size() < expected)
                trace.samples.append(0.0f);
        }
        trace.samples.append(block.samples);
    }
    return trace;
}

bool ExportService::writeMiniSeed(const QString &path, const QVector<ExportTrace> &traces,
                                  QString *error)
{
    if (traces.isEmpty()) {
        if (error)
            *error = QStringLiteral("没有可导出的数据");
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入 %1: %2").arg(path, file.errorString());
        return false;
    }

    qint64 writtenTraces = 0;
    for (const ExportTrace &trace : traces) {
        if (trace.samples.isEmpty() || trace.sampleRate <= 0.0)
            continue;

        qint16 factor = 1;
        qint16 multiplier = 1;
        encodeSampleRate(trace.sampleRate, factor, multiplier);

        int cursor = 0;
        int sequence = 1;
        while (cursor < trace.samples.size()) {
            const int count = qMin(kSamplesPerRecord, trace.samples.size() - cursor);
            QByteArray record(kRecordLength, '\0');

            putText(record, 0, 6, QStringLiteral("%1").arg(sequence, 6, 10, QLatin1Char('0')), true);
            record[6] = 'D';
            record[7] = ' ';

            putText(record, 8, 5, trace.id.station, true);
            putText(record, 13, 2, trace.id.location, true);
            putText(record, 15, 3, trace.id.channel, true);
            putText(record, 18, 2, trace.id.network, true);

            const qint64 recordStart =
                trace.startMs + qint64(double(cursor) / trace.sampleRate * 1000.0);
            const QDateTime dt = QDateTime::fromMSecsSinceEpoch(recordStart, Qt::UTC);
            const QDate date = dt.date();
            const int doy = date.dayOfYear();
            const int millis = dt.time().msec();

            putU16(record, 20, quint16(date.year()));
            putU16(record, 22, quint16(doy));
            record[24] = char(dt.time().hour());
            record[25] = char(dt.time().minute());
            record[26] = char(dt.time().second());
            record[27] = 0;
            putU16(record, 28, quint16(millis * 10));   // 0.0001 s 单位
            putU16(record, 30, quint16(count));
            putU16(record, 32, quint16(factor));
            putU16(record, 34, quint16(multiplier));
            record[36] = 0;   // activity flags
            record[37] = 0;   // io flags
            record[38] = 0;   // quality flags
            record[39] = 1;   // blockette count
            putI32(record, 40, 0);
            putU16(record, 44, quint16(kDataOffset));
            putU16(record, 46, 48);

            // blockette 1000：编码 4=float32，字序 1=大端，记录长度 2^9=512
            putU16(record, 48, 1000);
            putU16(record, 50, 0);
            record[52] = 4;
            record[53] = 1;
            record[54] = 9;
            record[55] = 0;

            for (int i = 0; i < count; ++i)
                putF32(record, kDataOffset + i * 4, trace.samples.at(cursor + i));

            if (file.write(record) != record.size()) {
                if (error)
                    *error = QStringLiteral("写入失败: %1").arg(file.errorString());
                return false;
            }
            cursor += count;
            ++sequence;
        }
        ++writtenTraces;
    }

    file.flush();
    file.close();
    if (writtenTraces == 0) {
        if (error)
            *error = QStringLiteral("没有可导出的数据");
        return false;
    }
    return true;
}

bool ExportService::writeSac(const QString &directory, const QVector<ExportTrace> &traces,
                             QString *error)
{
    QDir dir(directory);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("无法创建目录 %1").arg(directory);
        return false;
    }

    int written = 0;
    for (const ExportTrace &trace : traces) {
        if (trace.samples.isEmpty() || trace.sampleRate <= 0.0)
            continue;

        const QString fileName =
            QDir(directory).filePath(safeName(trace.id) + QStringLiteral(".sac"));
        QFile file(fileName);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (error)
                *error = QStringLiteral("无法写入 %1: %2").arg(fileName, file.errorString());
            return false;
        }

        QByteArray header(632, '\0');
        const double delta = 1.0 / trace.sampleRate;
        const int npts = trace.samples.size();

        auto putHeaderFloat = [&header](int index, float value) {
            putF32(header, index * 4, value);
        };
        auto putHeaderInt = [&header](int index, qint32 value) {
            putI32(header, 280 + index * 4, value);
        };

        putHeaderFloat(0, float(delta));                                   // delta
        putHeaderFloat(1, 0.0f);                                           // depmin
        putHeaderFloat(2, 0.0f);                                           // depmax
        putHeaderFloat(3, 1.0f);                                           // scale
        putHeaderFloat(5, 0.0f);                                           // b
        putHeaderFloat(6, float((npts - 1) * delta));                      // e
        putHeaderFloat(20, float(trace.info.latitude));                    // stla
        putHeaderFloat(21, float(trace.info.longitude));                   // stlo
        putHeaderFloat(22, float(trace.info.elevation));                   // stel
        putHeaderFloat(23, float(trace.info.dip));                         // stdp

        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(trace.startMs, Qt::UTC);
        putHeaderInt(0, dt.date().year());
        putHeaderInt(1, dt.date().dayOfYear());
        putHeaderInt(2, dt.time().hour());
        putHeaderInt(3, dt.time().minute());
        putHeaderInt(4, dt.time().second());
        putHeaderInt(5, dt.time().msec());
        putHeaderInt(6, 6);          // nvhdr
        putHeaderInt(9, npts);
        putHeaderInt(10, npts);
        putHeaderInt(12, npts);
        putHeaderInt(15, 1);         // iftype = 时间序列

        putText(header, 440, 8, trace.id.station, true);
        putText(header, 600, 8, trace.id.channel, true);
        putText(header, 608, 8, trace.id.network, true);
        putText(header, 624, 8, trace.info.sensorDescription, true);
        putText(header, 616, 8, TimeUtil::compact(trace.startMs), true);

        QByteArray body(npts * 4, '\0');
        for (int i = 0; i < npts; ++i)
            putF32(body, i * 4, trace.samples.at(i));

        file.write(header);
        file.write(body);
        file.close();
        ++written;
    }

    if (written == 0) {
        if (error)
            *error = QStringLiteral("没有可导出的数据");
        return false;
    }
    return true;
}

bool ExportService::writeCsv(const QString &path, const QVector<ExportTrace> &traces,
                             QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入 %1: %2").arg(path, file.errorString());
        return false;
    }

    file.write("# Vein CSV export\n");
    file.write("# 采样时间（UTC）, 采样值（counts）\n");

    int written = 0;
    for (const ExportTrace &trace : traces) {
        if (trace.samples.isEmpty() || trace.sampleRate <= 0.0)
            continue;
        const QString header = QStringLiteral(
                                   "# NET=%1 STA=%2 LOC=%3 CHA=%4 RATE=%5 START=%6 SAMPLES=%7\n")
                                   .arg(trace.id.network, trace.id.station, trace.id.location,
                                        trace.id.channel)
                                   .arg(trace.sampleRate)
                                   .arg(TimeUtil::iso(trace.startMs))
                                   .arg(trace.samples.size());
        file.write(header.toUtf8());

        for (int i = 0; i < trace.samples.size(); ++i) {
            const qint64 t = trace.startMs + qint64(double(i) / trace.sampleRate * 1000.0);
            const QString row = QStringLiteral("%1,%2\n")
                                    .arg(TimeUtil::iso(t))
                                    .arg(double(trace.samples.at(i)), 0, 'f', 4);
            file.write(row.toUtf8());
        }
        ++written;
    }

    file.close();
    if (written == 0) {
        if (error)
            *error = QStringLiteral("没有可导出的数据");
        return false;
    }
    return true;
}

} // namespace sw
