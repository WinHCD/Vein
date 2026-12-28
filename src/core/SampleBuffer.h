#pragma once

#include "core/Types.h"

#include <QVector>

namespace sw {

/**
 * 单通道波形数据存储。
 *
 * 数据以"连续段"(Segment) 组织：同一采样率且时间连续的数据追加进同一段，
 * 断记 / 采样率变化则新建段。好处是既能处理实时流式追加，又能正确表达
 * 数据缺口（波形上绘制断点，而非错误连线）。
 *
 * 提供按屏幕像素列聚合的包络查询，供渲染层 O(columns) 取数，
 * 避免整窗遍历全部采样点。
 */
class SampleBuffer
{
public:
    struct Segment
    {
        qint64 startMs = 0;
        double sampleRate = 0.0;
        QVector<float> samples;

        qint64 endMs() const
        {
            if (sampleRate <= 0.0)
                return startMs;
            return startMs + qint64(double(samples.size()) / sampleRate * 1000.0);
        }
    };

    explicit SampleBuffer(int maxSpanSeconds = 6 * 3600);

    void append(const SampleBlock &block);
    void clear();

    bool isEmpty() const { return m_segments.isEmpty(); }
    int segmentCount() const { return m_segments.size(); }
    const QVector<Segment> &segments() const { return m_segments; }

    qint64 startMs() const;
    qint64 endMs() const;
    int sampleCount() const;
    double sampleRate() const;
    qint64 bytesUsed() const;
    /// 缓冲区内的最大幅值（绝对值），供固定量程渲染使用
    float peakAbs() const { return m_peakAbs; }

    void setMaxSpanSeconds(int seconds);

    /// 生成 columns 列的 min/max 包络（渲染层核心入口）
    void envelope(qint64 t0, qint64 t1, int columns, QVector<ColumnEnvelope> &out) const;
    /// 查询指定时刻的采样值（游标读数）
    bool valueAt(qint64 t, float &value) const;
    /// 统计时间窗内的幅值范围
    bool rangeAt(qint64 t0, qint64 t1, float &minValue, float &maxValue) const;

    /// 导出用：按时间窗收集连续数据块
    QVector<SampleBlock> collect(qint64 t0, qint64 t1) const;

private:
    void trim();
    void mergeNeighbours(int index);
    void insertSegment(const Segment &segment);
    void recomputePeak();

    QVector<Segment> m_segments;
    qint64 m_maxSpanMs = 6LL * 3600 * 1000;
    float m_peakAbs = 0.0f;
};

} // namespace sw
