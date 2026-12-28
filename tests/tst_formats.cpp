#include "format/MiniSeed.h"
#include "format/Sac.h"
#include "format/SeedVolume.h"
#include "format/Steim.h"
#include "format/WaveformReader.h"
#include "storage/ExportService.h"

#include <QDir>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

using namespace sw;

namespace {

void writeBe32(QByteArray &data, int offset, quint32 value)
{
    qToBigEndian<quint32>(value, reinterpret_cast<uchar *>(data.data() + offset));
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

} // namespace

class FormatsTest : public QObject
{
    Q_OBJECT

private slots:
    void miniSeedRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        TraceId id{QStringLiteral("IU"), QStringLiteral("ANMO"), QStringLiteral("00"),
                   QStringLiteral("BHZ")};
        ExportTrace trace;
        trace.id = id;
        trace.sampleRate = 100.0;
        trace.startMs = 1735689600000LL;   // 2025-01-01T00:00:00Z
        trace.samples.resize(500);
        for (int i = 0; i < trace.samples.size(); ++i)
            trace.samples[i] = float(i) * 0.5f - 100.0f;

        const QString path = dir.filePath(QStringLiteral("test.mseed"));
        QString error;
        QVERIFY2(ExportService::writeMiniSeed(path, {trace}, &error), qPrintable(error));

        const QVector<SampleBlock> blocks = WaveformReader::readFile(path, &error);
        QVERIFY2(!blocks.isEmpty(), qPrintable(error));
        QCOMPARE(blocks.first().id.station, QStringLiteral("ANMO"));
        QCOMPARE(blocks.first().id.channel, QStringLiteral("BHZ"));
        QCOMPARE(blocks.first().id.network, QStringLiteral("IU"));
        QCOMPARE(blocks.first().startMs, trace.startMs);

        int total = 0;
        for (const SampleBlock &block : blocks)
            total += block.samples.size();
        QCOMPARE(total, trace.samples.size());

        // 逐点比对（float32 精度）
        int index = 0;
        for (const SampleBlock &block : blocks) {
            for (float value : block.samples) {
                QVERIFY(qAbs(value - trace.samples.at(index)) < 0.01f);
                ++index;
            }
        }
    }

    void steim1Decoding()
    {
        QByteArray frame(64, '\0');
        // word0：16 个 2 位标签；word1=X0、word2=Xn，数据字从 word3 起
        writeBe32(frame, 0, 0x01B00000u); // word3=01(4x8) word4=10(2x16) word5=11(1x32)
        writeBe32(frame, 4, 100);         // X0
        writeBe32(frame, 8, 100);         // Xn
        writeBe32(frame, 12, 0x00020304u); // 4 × 8 位差值 0 / 2 / 3 / 4
        writeBe32(frame, 16, 0x0007FFFDu); // 2 × 16 位差值 7 / -3
        writeBe32(frame, 20, 0xFFFFFFF3u); // 1 × 32 位差值 -13

        QVector<float> out;
        decodeSteim1(frame, 0, 64, 7, out);

        // 规约规定：首帧第一个差值槽位写入 X0（该差值被忽略），其余逐点累加
        QCOMPARE(out.size(), 7);
        QCOMPARE(out.at(0), 100.0f);
        QCOMPARE(out.at(1), 102.0f);
        QCOMPARE(out.at(2), 105.0f);
        QCOMPARE(out.at(3), 109.0f);
        QCOMPARE(out.at(4), 116.0f);
        QCOMPARE(out.at(5), 113.0f);
        QCOMPARE(out.at(6), 100.0f);
    }

    void steim2Decoding()
    {
        QByteArray frame(64, '\0');
        writeBe32(frame, 0, 0x01AC0000u); // word3=01 word4=10 word5=10 word6=11
        writeBe32(frame, 4, 1000);        // X0
        writeBe32(frame, 8, 1012);        // Xn
        writeBe32(frame, 12, 0x0005FD07u); // 4 × 8 位差值 0 / 5 / -3 / 7
        // nibble 10, dnib 11：三个 10 位差值 1 / -1 / 7
        writeBe32(frame, 16, 0xC0000000u | (1u << 20) | (0x3FFu << 10) | 7u);
        // nibble 10, dnib 10：两个 15 位差值 -16 / 4
        writeBe32(frame, 20, 0x80000000u | (0x7FF0u << 15) | 4u);
        // nibble 11, dnib 10：七个 4 位差值 1..7
        writeBe32(frame, 24, 0x81234567u);

        QVector<float> out;
        decodeSteim2(frame, 0, 64, 16, out);

        QCOMPARE(out.size(), 16);
        QCOMPARE(out.at(0), 1000.0f);
        QCOMPARE(out.at(1), 1005.0f);
        QCOMPARE(out.at(2), 1002.0f);
        QCOMPARE(out.at(3), 1009.0f);
        QCOMPARE(out.at(4), 1010.0f);
        QCOMPARE(out.at(5), 1009.0f);
        QCOMPARE(out.at(6), 1016.0f);
        QCOMPARE(out.at(7), 1000.0f);
        QCOMPARE(out.at(8), 1004.0f);
        QCOMPARE(out.at(9), 1005.0f);
        QCOMPARE(out.at(10), 1007.0f);
        QCOMPARE(out.at(15), 1032.0f); // 4 位差值 1..7 逐点累加
    }

    void sacRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        TraceId id{QStringLiteral("XB"), QStringLiteral("TEST"), QString(),
                   QStringLiteral("HHN")};
        ExportTrace trace;
        trace.id = id;
        trace.sampleRate = 50.0;
        trace.startMs = 1735689600000LL;
        trace.info.latitude = 30.5;
        trace.info.longitude = 103.2;
        trace.info.elevation = 480.0;
        trace.samples.resize(300);
        for (int i = 0; i < trace.samples.size(); ++i)
            trace.samples[i] = float(i - 150);

        QString error;
        QVERIFY2(ExportService::writeSac(dir.path(), {trace}, &error), qPrintable(error));

        const QFileInfoList written =
            QDir(dir.path()).entryInfoList({QStringLiteral("*.sac")}, QDir::Files);
        QCOMPARE(written.size(), 1);
        const QString path = written.first().absoluteFilePath();
        QVERIFY(QFile::exists(path));
        const QByteArray payload = readAll(path);
        QVERIFY(SacReader::isSac(payload));

        ChannelInfo info;
        const QVector<SampleBlock> blocks = SacReader::parse(payload, &info, &error);

        QVERIFY2(!blocks.isEmpty(), qPrintable(error));
        QCOMPARE(blocks.first().id.station, QStringLiteral("TEST"));
        QCOMPARE(blocks.first().id.channel, QStringLiteral("HHN"));
        QCOMPARE(blocks.first().samples.size(), trace.samples.size());
        QCOMPARE(qRound(blocks.first().sampleRate), 50);
        QVERIFY(qAbs(info.latitude - 30.5) < 1e-4);
        QVERIFY(qAbs(info.longitude - 103.2) < 1e-4);
    }

    void seedVolumeScan()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        ExportTrace trace;
        trace.id = TraceId{QStringLiteral("IC"), QStringLiteral("BJT"), QStringLiteral("00"),
                           QStringLiteral("BHZ")};
        trace.sampleRate = 100.0;
        trace.startMs = 1735689600000LL;
        trace.samples.resize(240);
        for (int i = 0; i < trace.samples.size(); ++i)
            trace.samples[i] = float(i % 17);

        const QString mseedPath = dir.filePath(QStringLiteral("part.mseed"));
        QString error;
        QVERIFY(ExportService::writeMiniSeed(mseedPath, {trace}, &error));

        QFile part(mseedPath);
        QVERIFY(part.open(QIODevice::ReadOnly));
        const QByteArray payload = part.readAll();
        part.close();

        // 模拟 SEED 卷：4096 字节控制头块 + 数据记录
        QByteArray volume(4096, ' ');
        volume.replace(0, 12, QByteArray("000001V 1.0 "));
        volume.append(payload);
        while (volume.size() % 4096 != 0)
            volume.append(' ');

        QVERIFY(SeedVolumeReader::isSeedVolume(volume));
        const QVector<SampleBlock> blocks = SeedVolumeReader::parse(volume, &error);
        QVERIFY2(!blocks.isEmpty(), qPrintable(error));
        QCOMPARE(blocks.first().id.station, QStringLiteral("BJT"));

        int total = 0;
        for (const SampleBlock &block : blocks)
            total += block.samples.size();
        QCOMPARE(total, trace.samples.size());
    }

    void realIrisRecordParsing()
    {
        // 真实数据样本：IU.ANMO.00.BHZ 40Hz 一分钟，
        // 由 IRIS/earthscope FDSN dataselect 服务返回（STEIM2 编码，512 字节记录）。
        // 期望值由 ObsPy 1.5.1（libmseed 2.x）读取同一文件得到：2400 点、首样本 305、
        // 最小值 -436、最大值 2099，作为逐点解码的正确性基准。
        const QString path =
            QStringLiteral(TEST_DATA_DIR "/iris_anmo_bhz.mseed");
        if (!QFile::exists(path))
            QSKIP("缺少真实样本文件");

        QString error;
        const QVector<SampleBlock> blocks = WaveformReader::readFile(path, &error);
        QVERIFY2(!blocks.isEmpty(), qPrintable(error));
        QCOMPARE(blocks.first().id.station, QStringLiteral("ANMO"));
        QCOMPARE(blocks.first().id.channel, QStringLiteral("BHZ"));
        QCOMPARE(blocks.first().id.network, QStringLiteral("IU"));
        QCOMPARE(qRound(blocks.first().sampleRate), 40);
        QVERIFY(blocks.first().startMs > 0);

        int total = 0;
        float lowest = 1e9f;
        float highest = -1e9f;
        float first = 0.0f;
        for (const SampleBlock &block : blocks) {
            if (total == 0 && !block.samples.isEmpty())
                first = block.samples.first();
            for (float v : block.samples) {
                lowest = qMin(lowest, v);
                highest = qMax(highest, v);
            }
            total += block.samples.size();
        }

        QCOMPARE(total, 2400);
        QCOMPARE(int(first), 305);
        QCOMPARE(int(lowest), -436);
        QCOMPARE(int(highest), 2099);
        // 5 条 512 字节记录均被识别（不因编码未知而丢弃）
        QVERIFY(blocks.size() >= 5);
    }

    void jtmRealDataCoverage()
    {
        // 诊断用：EarthScope 实时拉取的 JP.JTM 三分量 20 分钟数据，
        // ObsPy 验证每通道 24001 点、0 空洞，用于核对本解析器是否丢记录。
        const QString path = QStringLiteral("D:/Vein/build/jtm.mseed");
        if (!QFile::exists(path))
            QSKIP("缺少 JTM 样本");
        const QByteArray payload = readAll(path);
        int consumed = 0;
        QString error;
        const QVector<SampleBlock> blocks = MiniSeedReader::parseRecords(payload, &consumed, &error);
        QMap<QString, int> counts;
        QMap<QString, int> records;
        for (const SampleBlock &b : blocks) {
            counts[b.id.channel] += b.samples.size();
            records[b.id.channel] += 1;
        }
        for (auto it = counts.begin(); it != counts.end(); ++it) {
            qInfo("JTM %s 记录=%d 采样=%d", qPrintable(it.key()),
                  records.value(it.key()), it.value());
        }
        qInfo("JTM consumed=%d/%d blocks=%d", consumed, int(payload.size()), blocks.size());
        QCOMPARE(counts.size(), 3);
        QCOMPARE(counts.value(QStringLiteral("BHE")), 24001);
        QCOMPARE(counts.value(QStringLiteral("BHN")), 24001);
        QCOMPARE(counts.value(QStringLiteral("BHZ")), 24001);
    }

    void detectFormat()
    {
        QTemporaryDir dir;
        ExportTrace trace;
        trace.id = TraceId{QStringLiteral("IU"), QStringLiteral("ANMO"), QString(),
                           QStringLiteral("BHZ")};
        trace.sampleRate = 20.0;
        trace.startMs = 1735689600000LL;
        trace.samples.resize(60);

        const QString path = dir.filePath(QStringLiteral("a.mseed"));
        QVERIFY(ExportService::writeMiniSeed(path, {trace}));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll();
        QCOMPARE(WaveformReader::detectFormat(data), QStringLiteral("miniSEED"));
        QVERIFY(WaveformReader::supportedExtensions().contains(QStringLiteral("sac")));
    }

    void csvExport()
    {
        QTemporaryDir dir;
        ExportTrace trace;
        trace.id = TraceId{QStringLiteral("IU"), QStringLiteral("ANMO"), QString(),
                           QStringLiteral("BHZ")};
        trace.sampleRate = 10.0;
        trace.startMs = 1735689600000LL;
        trace.samples = {1.0f, 2.0f, 3.0f};

        const QString path = dir.filePath(QStringLiteral("out.csv"));
        QString error;
        QVERIFY2(ExportService::writeCsv(path, {trace}, &error), qPrintable(error));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains(QStringLiteral("ANMO")));
        QVERIFY(text.contains(QStringLiteral("3.0000")));
    }
};

QTEST_MAIN(FormatsTest)
#include "tst_formats.moc"
