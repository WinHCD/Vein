#pragma once

#include "core/SampleBuffer.h"
#include "core/Types.h"

#include <QHash>
#include <QObject>
#include <QVector>

class QTimer;

namespace sw {

/**
 * 多通道波形数据模型（平台无关）。
 *
 * - 以 NET.STA.LOC.CHA 为主键管理通道与数据缓冲
 * - 数据写入不直接触发布局刷新，而是 40ms 节流后统一发出 dataUpdated()，
 *   保证 100+ 通道实时滚动时 UI 线程不被信号风暴压垮
 */
class WaveformModel : public QObject
{
    Q_OBJECT
public:
    explicit WaveformModel(QObject *parent = nullptr);

    int channelCount() const { return m_channels.size(); }
    const ChannelInfo &channelInfo(int index) const;
    const SampleBuffer *buffer(int index) const;
    int indexOf(const TraceId &id) const;

    void ingest(const SampleBlock &block);
    void ingestMany(const QVector<SampleBlock> &blocks);
    void upsertChannel(const ChannelInfo &info);
    void removeChannel(const TraceId &id);
    void clear();

    bool isVisible(int index) const;
    void setVisible(int index, bool visible);
    void setAllVisible(bool visible);
    void setGain(int index, double gain);
    void setMaxSpanSeconds(int seconds);

    qint64 earliestMs() const;
    qint64 latestMs() const;
    double maxSampleRate() const;
    qint64 totalSamples() const;
    qint64 memoryBytes() const;

    int visibleCount() const;

signals:
    void channelsReset();
    void channelAdded(int index);
    void channelRemoved(int index);
    void channelUpdated(int index);
    void dataUpdated();

private:
    struct Channel
    {
        ChannelInfo info;
        SampleBuffer buffer{6 * 3600};
        bool visible = true;
    };

    void touch();
    void emitDataUpdated();

    QVector<Channel> m_channels;
    QHash<QString, int> m_index;
    QTimer *m_throttle = nullptr;
    bool m_dirty = false;
    int m_maxSpanSeconds = 6 * 3600;
};

} // namespace sw
