#include "core/SampleBuffer.h"

#include <QDateTime>
#include <QtMath>

#include <algorithm>
#include <limits>

namespace sw {

namespace {
constexpr int kMaxScanPerColumn = 96;   ///< 单像素列最多扫描的采样点数（超出则抽样）
}

SampleBuffer::SampleBuffer(int maxSpanSeconds)
    : m_maxSpanMs(qint64(maxSpanSeconds) * 1000)
{
}

void SampleBuffer::setMaxSpanSeconds(int seconds)
{
    m_maxSpanMs = qMax(60, seconds) * 1000LL;
    trim();
}

void SampleBuffer::clear()
{
    m_segments.clear();
    m_peakAbs = 0.0f;
}

void SampleBuffer::recomputePeak()
{
    m_peakAbs = 0.0f;
    for (const Segment &seg : m_segments) {
        for (float v : seg.samples) {
            const float a = qAbs(v);
            if (a > m_peakAbs)
                m_peakAbs = a;
        }
    }
}

qint64 SampleBuffer::startMs() const
{
    return m_segments.isEmpty() ? 0 : m_segments.first().startMs;
}

qint64 SampleBuffer::endMs() const
{
    return m_segments.isEmpty() ? 0 : m_segments.last().endMs();
}

int SampleBuffer::sampleCount() const
{
    int total = 0;
    for (const Segment &seg : m_segments)
        total += seg.samples.size();
    return total;
}

qint64 SampleBuffer::bytesUsed() const
{
    qint64 bytes = 0;
    for (const Segment &seg : m_segments)
        bytes += qint64(seg.samples.capacity()) * qint64(sizeof(float));
    return bytes;
}

double SampleBuffer::sampleRate() const
{
    return m_segments.isEmpty() ? 0.0 : m_segments.first().sampleRate;
}

void SampleBuffer::append(const SampleBlock &block)
{
    if (!block.isValid())
        return;

    for (float value : block.samples) {
        const float magnitude = qAbs(value);
        if (magnitude > m_peakAbs)
            m_peakAbs = magnitude;
    }

    if (m_segments.isEmpty()) {
        Segment seg;
        seg.startMs = block.startMs;
        seg.sampleRate = block.sampleRate;
        seg.samples = block.samples;
        m_segments.append(seg);
        trim();
        return;
    }

    // 与最后一段比较：同采样率且衔接（允许 2 个采样点的重叠 / 空隙）
    Segment &last = m_segments.last();
    const qint64 tolerance = qint64(2000.0 / block.sampleRate) + 1;
    const qint64 blockEnd = block.endMs();

    if (qFuzzyCompare(last.sampleRate, block.sampleRate)
        && block.startMs <= last.endMs() + tolerance
        && blockEnd >= last.startMs) {
        if (block.startMs < last.endMs()) {
            // 数据重叠：只追加尚未存在的部分
            const qint64 skip = qint64(double(last.endMs() - block.startMs) / 1000.0
                                       * block.sampleRate);
            const int offset = int(qBound<qint64>(0, skip, block.samples.size()));
            if (offset < block.samples.size())
                last.samples.append(block.samples.mid(offset));
        } else {
            last.samples.append(block.samples);
        }
        trim();
        return;
    }

    // 乱序到达（回填历史）：按起始时间定位插入
    int pos = m_segments.size();
    for (int i = 0; i < m_segments.size(); ++i) {
        if (block.startMs < m_segments.at(i).startMs) {
            pos = i;
            break;
        }
    }
    Segment seg;
    seg.startMs = block.startMs;
    seg.sampleRate = block.sampleRate;
    seg.samples = block.samples;

    // 诊断：记录拼接断点，便于定位波形断续来源
    if (!m_segments.isEmpty()) {
        const Segment &tail = m_segments.last();
        const qint64 gap = block.startMs - tail.endMs();
        // 每 2 秒最多一条：多路订阅时断点会成百上千次出现，逐条打印会把
        // Qt Creator 的「应用程序输出」刷死（曾经把 IDE 都卡住）
        static qint64 s_lastWarnMs = 0;
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (qAbs(gap) > 1 && qAbs(gap) < 120000 && nowMs - s_lastWarnMs > 2000) {
            s_lastWarnMs = nowMs;
            qWarning("SampleBuffer 断点: gap=%lldms rate=%.3f samples=%d",
                     gap, block.sampleRate, block.samples.size());
        }
    }

    m_segments.insert(pos, seg);
    mergeNeighbours(pos);
    trim();
}

void SampleBuffer::mergeNeighbours(int index)
{
    auto canMerge = [](const Segment &a, const Segment &b) {
        if (!qFuzzyCompare(a.sampleRate, b.sampleRate))
            return false;
        const qint64 tol = qint64(2000.0 / a.sampleRate) + 1;
        const qint64 gap = b.startMs - a.endMs();
        return gap <= tol && gap >= -tol;
    };

    if (index + 1 < m_segments.size() && canMerge(m_segments.at(index), m_segments.at(index + 1))) {
        Segment &a = m_segments[index];
        const Segment &b = m_segments.at(index + 1);
        qint64 skip = 0;
        if (b.startMs < a.endMs())
            skip = qint64(double(a.endMs() - b.startMs) / 1000.0 * a.sampleRate);
        const int offset = int(qBound<qint64>(0, skip, b.samples.size()));
        if (offset < b.samples.size())
            a.samples.append(b.samples.mid(offset));
        m_segments.remove(index + 1);
    }

    if (index > 0 && canMerge(m_segments.at(index - 1), m_segments.at(index))) {
        Segment &a = m_segments[index - 1];
        const Segment &b = m_segments.at(index);
        qint64 skip = 0;
        if (b.startMs < a.endMs())
            skip = qint64(double(a.endMs() - b.startMs) / 1000.0 * a.sampleRate);
        const int offset = int(qBound<qint64>(0, skip, b.samples.size()));
        if (offset < b.samples.size())
            a.samples.append(b.samples.mid(offset));
        m_segments.remove(index);
    }
}

void SampleBuffer::trim()
{
    if (m_segments.isEmpty())
        return;

    bool removedSegment = false;
    while (m_segments.size() > 1 && (endMs() - startMs()) > m_maxSpanMs + 60000) {
        m_segments.removeFirst();
        removedSegment = true;
    }
    if (removedSegment)
        recomputePeak();

    Segment &first = m_segments.first();
    const qint64 span = endMs() - first.startMs;
    if (span > m_maxSpanMs && first.samples.size() > 4096) {
        const double excessSamples = double(span - m_maxSpanMs) / 1000.0 * first.sampleRate;
        // 按 10% 缓冲批量裁剪，避免每次追加都搬移内存
        const int drop = int(qMin<double>(excessSamples + first.samples.size() * 0.05,
                                          first.samples.size() - 1));
        if (drop > 0) {
            first.samples.remove(0, drop);
            first.startMs += qint64(double(drop) / first.sampleRate * 1000.0);
            // 峰值可能来自被裁掉的旧数据，需要重算
            recomputePeak();
        }
    }
}

void SampleBuffer::envelope(qint64 t0, qint64 t1, int columns, QVector<ColumnEnvelope> &out) const
{
    if (columns <= 0 || t1 <= t0) {
        out.clear();
        return;
    }
    out.resize(columns);
    for (int i = 0; i < columns; ++i) {
        out[i] = ColumnEnvelope();
        out[i].valid = false;
    }

    const double msPerColumn = double(t1 - t0) / double(columns);

    for (const Segment &seg : m_segments) {
        const qint64 segEnd = seg.endMs();
        if (segEnd < t0 || seg.startMs > t1)
            continue;

        int colBegin = 0;
        int colEnd = columns;
        if (seg.startMs > t0)
            colBegin = int(double(seg.startMs - t0) / msPerColumn);
        if (segEnd < t1)
            colEnd = int(double(segEnd - t0) / msPerColumn) + 1;
        colBegin = qBound(0, colBegin, columns - 1);
        colEnd = qBound(colBegin + 1, colEnd, columns);

        const int n = seg.samples.size();
        const double spm = seg.sampleRate / 1000.0; // samples per ms

        for (int col = colBegin; col < colEnd; ++col) {
            const qint64 c0 = t0 + qint64(col * msPerColumn);
            const qint64 c1 = t0 + qint64((col + 1) * msPerColumn);

            qint64 i0 = qint64((c0 - seg.startMs) * spm);
            qint64 i1 = qint64((c1 - seg.startMs) * spm);
            if (i1 <= i0)
                i1 = i0 + 1;
            i0 = qBound<qint64>(qint64(0), i0, qint64(n - 1));
            i1 = qBound<qint64>(i0 + 1, i1, qint64(n));

            const int count = int(i1 - i0);
            const int step = qMax(1, count / kMaxScanPerColumn);

            float mn = seg.samples.at(int(i0));
            float mx = mn;
            for (int k = int(i0); k < int(i1); k += step) {
                const float v = seg.samples.at(k);
                if (v < mn)
                    mn = v;
                if (v > mx)
                    mx = v;
            }

            ColumnEnvelope &ce = out[col];
            if (!ce.valid) {
                ce.minValue = mn;
                ce.maxValue = mx;
                ce.firstValue = seg.samples.at(int(i0));
                ce.lastValue = seg.samples.at(int(i1 - 1));
                ce.valid = true;
            } else {
                ce.minValue = qMin(ce.minValue, mn);
                ce.maxValue = qMax(ce.maxValue, mx);
                ce.lastValue = seg.samples.at(int(i1 - 1));
            }
        }
    }
}

bool SampleBuffer::valueAt(qint64 t, float &value) const
{
    for (const Segment &seg : m_segments) {
        if (t < seg.startMs || t > seg.endMs())
            continue;
        const qint64 idx = qint64(double(t - seg.startMs) / 1000.0 * seg.sampleRate);
        if (idx < 0 || idx >= seg.samples.size())
            continue;
        value = seg.samples.at(int(idx));
        return true;
    }
    return false;
}

bool SampleBuffer::rangeAt(qint64 t0, qint64 t1, float &minValue, float &maxValue) const
{
    bool found = false;
    for (const Segment &seg : m_segments) {
        if (seg.endMs() < t0 || seg.startMs > t1)
            continue;
        const double spm = seg.sampleRate / 1000.0;
        qint64 i0 = qint64((qMax(t0, seg.startMs) - seg.startMs) * spm);
        qint64 i1 = qint64((qMin(t1, seg.endMs()) - seg.startMs) * spm) + 1;
        i0 = qBound<qint64>(0, i0, seg.samples.size() - 1);
        i1 = qBound<qint64>(i0 + 1, i1, qint64(seg.samples.size()));
        const int step = qMax(1, int(i1 - i0) / 4096);
        for (qint64 k = i0; k < i1; k += step) {
            const float v = seg.samples.at(int(k));
            if (!found) {
                minValue = maxValue = v;
                found = true;
            } else {
                minValue = qMin(minValue, v);
                maxValue = qMax(maxValue, v);
            }
        }
    }
    return found;
}

QVector<SampleBlock> SampleBuffer::collect(qint64 t0, qint64 t1) const
{
    QVector<SampleBlock> blocks;
    for (const Segment &seg : m_segments) {
        const qint64 a = qMax(t0, seg.startMs);
        const qint64 b = qMin(t1, seg.endMs());
        if (b <= a)
            continue;
        const double spm = seg.sampleRate / 1000.0;
        int i0 = int(qBound<qint64>(0, qint64((a - seg.startMs) * spm), seg.samples.size() - 1));
        int i1 = int(qBound<qint64>(i0 + 1, qint64((b - seg.startMs) * spm), seg.samples.size()));
        SampleBlock block;
        block.startMs = seg.startMs + qint64(double(i0) / seg.sampleRate * 1000.0);
        block.sampleRate = seg.sampleRate;
        block.samples = seg.samples.mid(i0, i1 - i0);
        blocks.append(block);
    }
    return blocks;
}

} // namespace sw
