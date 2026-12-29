#include "core/SampleBuffer.h"
#include "core/WaveformModel.h"

#include <QSignalSpy>
#include <QtTest>

#include <cmath>

using namespace sw;

namespace {

SampleBlock makeBlock(const QString &sta, qint64 startMs, int count, double rate,
                      float offset = 0.0f)
{
    SampleBlock block;
    block.id.network = QStringLiteral("SW");
    block.id.station = sta;
    block.id.location = QStringLiteral("00");
    block.id.channel = QStringLiteral("BHZ");
    block.startMs = startMs;
    block.sampleRate = rate;
    block.samples.resize(count);
    for (int i = 0; i < count; ++i)
        block.samples[i] = offset + float(std::sin(double(i) * 0.1) * 100.0);
    return block;
}

} // namespace

class ModelTest : public QObject
{
    Q_OBJECT

private slots:
    void appendMergesContinuousData()
    {
        SampleBuffer buffer;
        buffer.append(makeBlock(QStringLiteral("A"), 1000, 100, 100.0, 0.0f));
        buffer.append(makeBlock(QStringLiteral("A"), 2000, 100, 100.0, 10.0f));

        QCOMPARE(buffer.segmentCount(), 1);
        QCOMPARE(buffer.sampleCount(), 200);
        QCOMPARE(buffer.startMs(), 1000LL);
        QVERIFY(buffer.endMs() >= 2990);
    }

    void gapCreatesSeparateSegment()
    {
        SampleBuffer buffer;
        buffer.append(makeBlock(QStringLiteral("A"), 0, 100, 100.0));
        buffer.append(makeBlock(QStringLiteral("A"), 5000, 100, 100.0));
        QCOMPARE(buffer.segmentCount(), 2);
    }

    void overlapDoesNotDuplicateSamples()
    {
        SampleBuffer buffer;
        buffer.append(makeBlock(QStringLiteral("A"), 0, 100, 100.0));
        buffer.append(makeBlock(QStringLiteral("A"), 500, 100, 100.0));   // 重叠 50 点
        QCOMPARE(buffer.segmentCount(), 1);
        QCOMPARE(buffer.sampleCount(), 150);
    }

    void envelopeMatchesBruteForce()
    {
        SampleBuffer buffer;
        const SampleBlock block = makeBlock(QStringLiteral("A"), 0, 6000, 100.0);
        buffer.append(block);

        QVector<ColumnEnvelope> envelope;
        buffer.envelope(0, 10000, 100, envelope);   // 10 秒窗 / 100 列 = 10 点每列

        QCOMPARE(envelope.size(), 100);
        for (int col = 0; col < 100; ++col) {
            const int begin = col * 10;
            const int end = begin + 10;
            float mn = 1e9f;
            float mx = -1e9f;
            for (int i = begin; i < end && i < block.samples.size(); ++i) {
                mn = qMin(mn, block.samples.at(i));
                mx = qMax(mx, block.samples.at(i));
            }
            QVERIFY(envelope.at(col).valid);
            QVERIFY(qAbs(envelope.at(col).minValue - mn) < 1e-3f);
            QVERIFY(qAbs(envelope.at(col).maxValue - mx) < 1e-3f);
        }
    }

    void valueAndRangeQueries()
    {
        SampleBuffer buffer;
        const SampleBlock block = makeBlock(QStringLiteral("A"), 1000, 500, 100.0);
        buffer.append(block);

        float value = 0.0f;
        QVERIFY(buffer.valueAt(1000, value));
        QVERIFY(qAbs(value - block.samples.first()) < 1e-3f);
        QVERIFY(buffer.valueAt(2000, value));

        float mn = 0.0f;
        float mx = 0.0f;
        QVERIFY(buffer.rangeAt(1000, 2000, mn, mx));
        QVERIFY(mx > mn);
        QVERIFY(!buffer.valueAt(-5000, value));
    }

    void trimmingKeepsRecentData()
    {
        SampleBuffer buffer(10);   // 仅保留最近 10 秒
        for (int i = 0; i < 40; ++i)
            buffer.append(makeBlock(QStringLiteral("A"), i * 5000, 500, 100.0));

        // 设计允许 maxSpan + 60s 的段级冗余，但总样本必须被裁剪
        QVERIFY(buffer.sampleCount() < 40 * 500);
        QVERIFY(buffer.endMs() - buffer.startMs() <= 10 * 1000 + 60000);
        QVERIFY(buffer.startMs() > 0);
    }

    void modelIngestAndThrottle()
    {
        WaveformModel model;
        QSignalSpy spy(&model, &WaveformModel::dataUpdated);

        QVector<SampleBlock> blocks;
        for (int i = 0; i < 8; ++i)
            blocks.append(makeBlock(QStringLiteral("S%1").arg(i), 0, 100, 100.0));
        model.ingestMany(blocks);

        QCOMPARE(model.channelCount(), 8);
        QCOMPARE(model.visibleCount(), 8);

        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 1000);
        QVERIFY(model.totalSamples() == 800);
        QVERIFY(model.latestMs() > 0);

        model.setVisible(0, false);
        QCOMPARE(model.visibleCount(), 7);

        model.setGain(1, 2.5);
        QCOMPARE(model.channelInfo(1).gain, 2.5);

        const SampleBuffer *buffer = model.buffer(2);
        QVERIFY(buffer != nullptr);
        const QVector<SampleBlock> collected = buffer->collect(0, 1000);
        QCOMPARE(collected.size(), 1);
        QCOMPARE(collected.first().samples.size(), 100);
    }

    void batchChannelCreationEmitsSingleReset()
    {
        WaveformModel model;
        model.setMaxChannels(256);   // 本用例关心批量行为，先放宽通道上限
        QSignalSpy reset(&model, &WaveformModel::channelsReset);
        QSignalSpy updated(&model, &WaveformModel::channelUpdated);

        // 通配订阅（台站填 *）会一次涌入几十上百个新通道：
        // 整批只允许排序/重置一次，否则 O(N²) + 界面反复重建会假死
        QVector<SampleBlock> blocks;
        for (int i = 0; i < 200; ++i)
            blocks.append(makeBlock(QStringLiteral("ST%1").arg(i, 3, 10, QLatin1Char('0')),
                                    0, 50, 100.0));
        model.ingestMany(blocks);

        QCOMPARE(model.channelCount(), 200);
        QCOMPARE(reset.count(), 1);

        // 已有通道后续到包只更新时间范围，不再逐个发 channelUpdated
        QVector<SampleBlock> more;
        for (int i = 0; i < 200; ++i)
            more.append(makeBlock(QStringLiteral("ST%1").arg(i, 3, 10, QLatin1Char('0')),
                                  500, 50, 100.0, 1.0f));
        model.ingestMany(more);

        QCOMPARE(reset.count(), 1);
        QCOMPARE(updated.count(), 0);
        QCOMPARE(model.totalSamples(), 20000);

        // 通道上限：通配订阅涌入过多台站时只收上限内的，并只提示一次
        WaveformModel limited;
        limited.setMaxChannels(64);
        QSignalSpy limitHit(&limited, &WaveformModel::channelLimitHit);
        QVector<SampleBlock> flood;
        for (int i = 0; i < 120; ++i)
            flood.append(makeBlock(QStringLiteral("FL%1").arg(i, 3, 10, QLatin1Char('0')),
                                   0, 20, 100.0));
        limited.ingestMany(flood);
        QCOMPARE(limited.channelCount(), 64);
        QCOMPARE(limitHit.count(), 1);
        QCOMPARE(limitHit.first().first().toInt(), 64);
    }

    void removedChannelUpdatesIndex()
    {
        WaveformModel model;
        model.ingest(makeBlock(QStringLiteral("XXX"), 0, 50, 100.0));
        QCOMPARE(model.channelCount(), 1);
        TraceId id = model.channelInfo(0).id;
        model.removeChannel(id);
        QCOMPARE(model.channelCount(), 0);
        QCOMPARE(model.indexOf(id), -1);
    }
};

QTEST_MAIN(ModelTest)
#include "tst_model.moc"
