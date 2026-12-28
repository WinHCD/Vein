#include "core/WaveformModel.h"

#include <QTimer>
#include <algorithm>

namespace sw {

WaveformModel::WaveformModel(QObject *parent)
    : QObject(parent)
{
    m_throttle = new QTimer(this);
    m_throttle->setSingleShot(true);
    m_throttle->setInterval(40);
    connect(m_throttle, &QTimer::timeout, this, &WaveformModel::emitDataUpdated);
}

const ChannelInfo &WaveformModel::channelInfo(int index) const
{
    static const ChannelInfo empty;
    if (index < 0 || index >= m_channels.size())
        return empty;
    return m_channels.at(index).info;
}

const SampleBuffer *WaveformModel::buffer(int index) const
{
    if (index < 0 || index >= m_channels.size())
        return nullptr;
    return &m_channels.at(index).buffer;
}

int WaveformModel::indexOf(const TraceId &id) const
{
    return m_index.value(id.toString(), -1);
}

void WaveformModel::upsertChannel(const ChannelInfo &info)
{
    const QString key = info.id.toString();
    auto it = m_index.constFind(key);
    if (it != m_index.constEnd()) {
        Channel &ch = m_channels[it.value()];
        const ChannelInfo old = ch.info;
        const qint64 s = ch.info.startMs;
        const qint64 e = ch.info.endMs;
        const double rate = ch.info.sampleRate > 0 ? ch.info.sampleRate : info.sampleRate;
        const double gain = ch.info.gain;
        const QString unit = info.unit.isEmpty() ? ch.info.unit : info.unit;
        ch.info = info;
        // 数据首包上报的占位信息不带台站元数据，不能把已解析到的经纬度/灵敏度等覆盖掉
        if (!info.hasStationMeta && old.hasStationMeta) {
            ch.info.latitude = old.latitude;
            ch.info.longitude = old.longitude;
            ch.info.elevation = old.elevation;
            ch.info.azimuth = old.azimuth;
            ch.info.dip = old.dip;
            ch.info.scaleFactor = old.scaleFactor;
            ch.info.sensorDescription = old.sensorDescription;
            ch.info.responseSummary = old.responseSummary;
            ch.info.hasStationMeta = true;
        }
        ch.info.startMs = s ? s : info.startMs;
        ch.info.endMs = e ? e : info.endMs;
        ch.info.sampleRate = rate;
        ch.info.gain = gain;
        ch.info.unit = unit;
        emit channelUpdated(it.value());
        return;
    }

    Channel ch;
    ch.info = info;
    ch.buffer.setMaxSpanSeconds(m_maxSpanSeconds);
    m_channels.append(ch);
    m_index.insert(key, m_channels.size() - 1);

    // 按 NET.STA.LOC.CHA 排序，保证多次接入顺序一致
    std::sort(m_channels.begin(), m_channels.end(),
              [](const Channel &a, const Channel &b) {
                  return a.info.id.toString() < b.info.id.toString();
              });
    m_index.clear();
    for (int i = 0; i < m_channels.size(); ++i)
        m_index.insert(m_channels.at(i).info.id.toString(), i);

    emit channelsReset();
    emit channelAdded(indexOf(info.id));
}

void WaveformModel::removeChannel(const TraceId &id)
{
    const int idx = indexOf(id);
    if (idx < 0)
        return;
    m_channels.remove(idx);
    m_index.clear();
    for (int i = 0; i < m_channels.size(); ++i)
        m_index.insert(m_channels.at(i).info.id.toString(), i);
    emit channelRemoved(idx);
    emit channelsReset();
}

void WaveformModel::clear()
{
    m_channels.clear();
    m_index.clear();
    emit channelsReset();
    emit dataUpdated();
}

void WaveformModel::ingest(const SampleBlock &block)
{
    if (!block.isValid())
        return;
    int idx = indexOf(block.id);
    if (idx < 0) {
        ChannelInfo info;
        info.id = block.id;
        info.sampleRate = block.sampleRate;
        info.startMs = block.startMs;
        info.endMs = block.endMs();
        info.streaming = true;
        upsertChannel(info);
        idx = indexOf(block.id);
        if (idx < 0)
            return;
    }

    Channel &ch = m_channels[idx];
    ch.buffer.append(block);
    ch.info.startMs = ch.buffer.startMs();
    ch.info.endMs = ch.buffer.endMs();
    if (ch.info.sampleRate <= 0.0)
        ch.info.sampleRate = block.sampleRate;

    touch();
}

void WaveformModel::ingestMany(const QVector<SampleBlock> &blocks)
{
    for (const SampleBlock &b : blocks)
        ingest(b);
}

void WaveformModel::touch()
{
    m_dirty = true;
    if (!m_throttle->isActive())
        m_throttle->start();
}

void WaveformModel::emitDataUpdated()
{
    if (!m_dirty)
        return;
    m_dirty = false;
    emit dataUpdated();
}

bool WaveformModel::isVisible(int index) const
{
    if (index < 0 || index >= m_channels.size())
        return false;
    return m_channels.at(index).visible;
}

void WaveformModel::setVisible(int index, bool visible)
{
    if (index < 0 || index >= m_channels.size())
        return;
    if (m_channels[index].visible == visible)
        return;
    m_channels[index].visible = visible;
    emit channelUpdated(index);
    emit dataUpdated();
}

void WaveformModel::setAllVisible(bool visible)
{
    for (int i = 0; i < m_channels.size(); ++i)
        m_channels[i].visible = visible;
    emit channelsReset();
    emit dataUpdated();
}

void WaveformModel::setGain(int index, double gain)
{
    if (index < 0 || index >= m_channels.size())
        return;
    m_channels[index].info.gain = gain;
    emit channelUpdated(index);
    emit dataUpdated();
}

void WaveformModel::setMaxSpanSeconds(int seconds)
{
    m_maxSpanSeconds = seconds;
    for (Channel &ch : m_channels)
        ch.buffer.setMaxSpanSeconds(seconds);
}

qint64 WaveformModel::earliestMs() const
{
    qint64 t = 0;
    for (const Channel &ch : m_channels) {
        if (ch.buffer.isEmpty())
            continue;
        if (t == 0 || ch.buffer.startMs() < t)
            t = ch.buffer.startMs();
    }
    return t;
}

qint64 WaveformModel::latestMs() const
{
    qint64 t = 0;
    for (const Channel &ch : m_channels)
        t = qMax(t, ch.buffer.endMs());
    return t;
}

double WaveformModel::maxSampleRate() const
{
    double rate = 0.0;
    for (const Channel &ch : m_channels)
        rate = qMax(rate, ch.info.sampleRate);
    return rate;
}

qint64 WaveformModel::totalSamples() const
{
    qint64 total = 0;
    for (const Channel &ch : m_channels)
        total += ch.buffer.sampleCount();
    return total;
}

qint64 WaveformModel::memoryBytes() const
{
    qint64 bytes = 0;
    for (const Channel &ch : m_channels)
        bytes += ch.buffer.bytesUsed();
    return bytes;
}

int WaveformModel::visibleCount() const
{
    int n = 0;
    for (const Channel &ch : m_channels) {
        if (ch.visible)
            ++n;
    }
    return n;
}

} // namespace sw
