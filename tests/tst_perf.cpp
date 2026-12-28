#include "core/SampleBuffer.h"
#include "core/WaveformModel.h"
#include "storage/ExportService.h"

#include <QElapsedTimer>
#include <QtTest>

#include <cmath>

using namespace sw;

/**
 * 性能基准：模拟 100+ 通道 × 100 Hz 实时数据，
 * 验证渲染取数（包络计算）与数据写入耗时满足 30fps 实时滚动要求。
 */
class PerfTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qInfo() << "性能基准开始";
    }

    void hundredChannelEnvelopeBudget()
    {
        const int channels = 120;
        const int rate = 100;
        const int seconds = 600;
        const int samples = rate * seconds;

        WaveformModel model;
        QVector<SampleBlock> blocks;
        blocks.reserve(channels);
        for (int ch = 0; ch < channels; ++ch) {
            SampleBlock block;
            block.id.network = QStringLiteral("SW");
            block.id.station = QStringLiteral("P%1").arg(ch, 3, 10, QLatin1Char('0'));
            block.id.location = QStringLiteral("00");
            block.id.channel = QStringLiteral("BHZ");
            block.startMs = 1735689600000LL;
            block.sampleRate = rate;
            block.samples.resize(samples);
            for (int i = 0; i < samples; ++i) {
                block.samples[i] = float(std::sin(double(i) * 0.02) * 500.0
                                         + std::sin(double(i) * 0.31) * 30.0);
            }
            blocks.append(block);
        }

        QElapsedTimer timer;
        timer.start();
        model.ingestMany(blocks);
        const double ingestMs = double(timer.nsecsElapsed()) / 1e6;
        qInfo("写入 %d 通道 × %d 采样点耗时 %.1f ms（%.1f MB）", channels, samples, ingestMs,
              double(model.memoryBytes()) / 1048576.0);

        QCOMPARE(model.channelCount(), channels);
        QVERIFY(model.totalSamples() == qint64(channels) * samples);

        // 模拟 1080 像素宽的一帧取数
        const int columns = 1080;
        const qint64 start = 1735689600000LL;
        const qint64 end = start + qint64(seconds) * 1000;
        QVector<ColumnEnvelope> envelope;
        envelope.reserve(columns);

        timer.restart();
        for (int ch = 0; ch < channels; ++ch) {
            const SampleBuffer *buffer = model.buffer(ch);
            buffer->envelope(start, end, columns, envelope);
        }
        const double envelopeMs = double(timer.nsecsElapsed()) / 1e6;
        qInfo("120 通道 × 1080 列包络计算耗时 %.1f ms (%.2f ms/通道)", envelopeMs,
              envelopeMs / channels);

        QVERIFY2(envelopeMs < 300.0, "整帧包络计算应低于 300ms");

        // 放大到 1 秒窗（1 点/像素）时的取数耗时
        const qint64 zoomEnd = start + 1000;
        timer.restart();
        for (int ch = 0; ch < channels; ++ch)
            model.buffer(ch)->envelope(start, zoomEnd, columns, envelope);
        const double zoomMs = double(timer.nsecsElapsed()) / 1e6;
        qInfo("120 通道放大态包络耗时 %.1f ms", zoomMs);
        QVERIFY2(zoomMs < 200.0, "放大态取数应低于 200ms");

        // 导出拼接耗时
        QVector<ExportTrace> traces;
        timer.restart();
        for (int ch = 0; ch < channels; ++ch) {
            const SampleBuffer *buffer = model.buffer(ch);
            const QVector<SampleBlock> collected = buffer->collect(start, end);
            traces.append(ExportService::merge(model.channelInfo(ch).id, rate, collected,
                                               model.channelInfo(ch)));
        }
        const double mergeMs = double(timer.nsecsElapsed()) / 1e6;
        qInfo("导出拼接 %d 通道耗时 %.1f ms", traces.size(), mergeMs);
        QVERIFY(traces.size() == channels);
        QVERIFY2(mergeMs < 500.0, "导出拼接应低于 500ms");
    }

    void incrementalAppendLatency()
    {
        const int channels = 120;
        const int rate = 100;
        WaveformModel model;

        QVector<SampleBlock> history;
        for (int ch = 0; ch < channels; ++ch) {
            SampleBlock block;
            block.id.network = QStringLiteral("SW");
            block.id.station = QStringLiteral("P%1").arg(ch, 3, 10, QLatin1Char('0'));
            block.id.channel = QStringLiteral("BHZ");
            block.startMs = 1735689600000LL;
            block.sampleRate = rate;
            block.samples.resize(rate * 300);
            for (float &value : block.samples)
                value = 1.0f;
            history.append(block);
        }
        model.ingestMany(history);

        // 模拟每秒到达 1 秒数据（共 60 次）
        QElapsedTimer timer;
        timer.start();
        qint64 startMs = 1735689600000LL + 300000;
        for (int second = 0; second < 60; ++second) {
            QVector<SampleBlock> frame;
            for (int ch = 0; ch < channels; ++ch) {
                SampleBlock block = history.at(ch);
                block.startMs = startMs;
                block.samples.resize(rate);
                frame.append(block);
            }
            model.ingestMany(frame);
            startMs += 1000;
        }
        const double appendMs = double(timer.nsecsElapsed()) / 1e6;
        qInfo("60 帧 × 120 通道增量写入总耗时 %.1f ms（单帧 %.2f ms）", appendMs, appendMs / 60.0);
        QVERIFY2(appendMs / 60.0 < 16.0, "单帧写入应低于 16ms（满足 60fps 余量）");
    }
};

QTEST_MAIN(PerfTest)
#include "tst_perf.moc"
