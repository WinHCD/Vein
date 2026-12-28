#include "data/DemoSource.h"

#include <QDateTime>
#include <QRandomGenerator>
#include <QTimer>
#include <QtMath>

namespace sw {

DemoSource::DemoSource(const SourceConfig &config, QObject *parent)
    : IDataSource(parent)
    , m_config(config)
{
}

void DemoSource::start()
{
    if (isRunning())
        return;
    setRunning(true);

    const int count = qBound(1, m_config.demoChannels, 256);
    static const char *components[] = {"BHZ", "BHN", "BHE", "HHZ", "HHN", "HHE"};
    static const char *stations[] = {"DEMO", "TEST", "SIM01", "SIM02", "SIM03"};
    m_ids.clear();
    for (int i = 0; i < count; ++i) {
        TraceId id;
        id.network = QStringLiteral("SW");
        id.station = QString::fromLatin1(stations[(i / 3) % 5]);
        id.location = QStringLiteral("00");
        id.channel = QString::fromLatin1(components[i % 6]);
        if (i >= 30)
            id.station += QString::number(i / 6);
        m_ids.append(id);
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 duration = qint64(m_config.durationSeconds > 0 ? m_config.durationSeconds : 600) * 1000;
    m_eventStartMs = now - duration / 2;
    m_nextMs = (now - duration) / 1000 * 1000;

    setStatus(QStringLiteral("模拟源 · %1 通道 · %2 Hz").arg(count).arg(m_rate));

    QVector<ChannelInfo> infos;
    infos.reserve(count);
    for (const TraceId &id : m_ids) {
        ChannelInfo info;
        info.id = id;
        info.sampleRate = m_rate;
        info.startMs = m_nextMs;
        info.endMs = now;
        info.streaming = true;
        info.latitude = 30.0 + (QRandomGenerator::global()->bounded(200) - 100) / 100.0;
        info.longitude = 103.0 + (QRandomGenerator::global()->bounded(200) - 100) / 100.0;
        info.elevation = 500.0;
        info.azimuth = 0.0;
        info.dip = -90.0;
        info.sensorDescription = QStringLiteral("模拟宽带地震计");
        info.responseSummary = QStringLiteral("内置模拟通道");
        infos.append(info);
    }
    emit channelsReady(infos);

    generate(m_nextMs, now);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &DemoSource::emitFrame);
    m_timer->start();
}

void DemoSource::stop()
{
    if (m_timer) {
        m_timer->stop();
        m_timer->deleteLater();
        m_timer = nullptr;
    }
    setRunning(false);
    setStatus(QStringLiteral("已停止"));
}

void DemoSource::generate(qint64 fromMs, qint64 toMs)
{
    if (toMs <= fromMs)
        return;

    const double dt = 1000.0 / double(m_rate);
    const int samples = int((toMs - fromMs) / dt);
    if (samples <= 0)
        return;

    QVector<SampleBlock> blocks;
    blocks.reserve(m_ids.size());

    for (int ch = 0; ch < m_ids.size(); ++ch) {
        const quint32 seed = quint32(ch * 7919 + 17);
        QRandomGenerator rng(seed);
        const double noise = 40.0 + 25.0 * (ch % 5);
        const double center = double(ch % 3) * 0.35;

        SampleBlock block;
        block.id = m_ids.at(ch);
        block.startMs = fromMs;
        block.sampleRate = double(m_rate);
        block.samples.resize(samples);

        for (int i = 0; i < samples; ++i) {
            const qint64 t = fromMs + qint64(i * dt);
            const double seconds = double(t - fromMs) / 1000.0;
            const double gauss = (rng.generateDouble() - 0.5) * 2.0;
            double v = gauss * noise;
            v += 6.0 * std::sin(2.0 * M_PI * 0.17 * seconds + center);
            v += 2.5 * std::sin(2.0 * M_PI * 1.3 * seconds + double(ch));

            const double sinceEvent = double(t - m_eventStartMs) / 1000.0;
            if (sinceEvent > 0.0 && sinceEvent < 45.0) {
                const double envelope = std::exp(-sinceEvent / 9.0) * 1400.0;
                v += envelope * std::sin(2.0 * M_PI * 1.8 * sinceEvent)
                    * (0.6 + 0.4 * std::sin(double(ch) * 0.7));
            }
            block.samples[i] = float(v);
        }
        blocks.append(block);
    }

    emit blocksReady(blocks);
}

void DemoSource::emitFrame()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch() / 1000 * 1000;
    if (m_nextMs <= 0)
        m_nextMs = now - 1000;
    generate(m_nextMs, now);
    m_nextMs = now;
    setStatus(QStringLiteral("模拟源 · %1 通道 · 实时").arg(m_ids.size()));
}

} // namespace sw
