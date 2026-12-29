#include "render/WaveformItem.h"

#include "core/SampleBuffer.h"
#include "core/WaveformModel.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QSGFlatColorMaterial>
#include <QSGGeometryNode>
#include <QtMath>

namespace sw {

namespace {

QSGGeometryNode *createLayer(const QColor &color, QSGGeometry::DrawingMode mode)
{
    auto *node = new QSGGeometryNode;
    auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
    geometry->setDrawingMode(mode);
    geometry->setLineWidth(1.0f);
    node->setGeometry(geometry);
    node->setFlag(QSGNode::OwnsGeometry);

    auto *material = new QSGFlatColorMaterial;
    material->setColor(color);
    material->setFlag(QSGMaterial::Blending, true);
    node->setMaterial(material);
    node->setFlag(QSGNode::OwnsMaterial);
    return node;
}

void applyLines(QSGGeometryNode *node, const QVector<QPointF> &points, const QColor &color)
{
    if (!node)
        return;
    auto *geometry = node->geometry();
    static_cast<QSGFlatColorMaterial *>(node->material())->setColor(color);

    const int count = points.size();
    geometry->allocate(count, 0);
    QSGGeometry::Point2D *vertices = geometry->vertexDataAsPoint2D();
    for (int i = 0; i < count; ++i) {
        vertices[i].x = float(points.at(i).x());
        vertices[i].y = float(points.at(i).y());
    }
    node->markDirty(QSGNode::DirtyGeometry);
}

void applyStrip(QSGGeometryNode *node, const QRectF &rect, const QColor &color)
{
    if (!node)
        return;
    auto *geometry = node->geometry();
    static_cast<QSGFlatColorMaterial *>(node->material())->setColor(color);
    if (rect.width() <= 0.0 || rect.height() <= 0.0) {
        geometry->allocate(0, 0);
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }
    geometry->allocate(4, 0);
    QSGGeometry::Point2D *v = geometry->vertexDataAsPoint2D();
    v[0].x = float(rect.left());
    v[0].y = float(rect.top());
    v[1].x = float(rect.right());
    v[1].y = float(rect.top());
    v[2].x = float(rect.left());
    v[2].y = float(rect.bottom());
    v[3].x = float(rect.right());
    v[3].y = float(rect.bottom());
    node->markDirty(QSGNode::DirtyGeometry);
}

qint64 niceStep(qint64 spanMs, double targetTicks)
{
    static const qint64 steps[] = {50, 100, 200, 250, 500,
                                   1000, 2000, 5000, 10000, 15000, 30000,
                                   60000, 120000, 300000, 600000, 900000, 1800000,
                                   3600000, 7200000, 10800000, 21600000,
                                   43200000, 86400000};
    const double raw = double(spanMs) / qMax(1.0, targetTicks);
    for (qint64 step : steps) {
        if (double(step) >= raw)
            return step;
    }
    return steps[sizeof(steps) / sizeof(steps[0]) - 1];
}

} // namespace

WaveformItem::WaveformItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setAntialiasing(false);
}

void WaveformItem::setModel(WaveformModel *model)
{
    if (m_model == model)
        return;
    if (m_model)
        m_model->disconnect(this);
    m_model = model;
    if (m_model) {
        connect(m_model, &WaveformModel::dataUpdated, this, &WaveformItem::scheduleRebuild);
        connect(m_model, &WaveformModel::channelsReset, this, [this]() {
            m_visibleDirty = true;
            scheduleRebuild();
        });
        connect(m_model, &WaveformModel::channelUpdated, this, &WaveformItem::scheduleRebuild);
    }
    m_visibleDirty = true;
    scheduleRebuild();
    emit modelChanged();
    emit layoutChanged();
}

void WaveformItem::setViewStartMs(qint64 value)
{
    if (m_viewStart == value)
        return;
    m_viewStart = value;
    scheduleRebuild();
    emit viewChanged();
}

void WaveformItem::setViewEndMs(qint64 value)
{
    if (m_viewEnd == value)
        return;
    m_viewEnd = value;
    scheduleRebuild();
    emit viewChanged();
}

void WaveformItem::setRowHeight(double value)
{
    value = qBound(6.0, value, 480.0);
    if (qFuzzyCompare(m_rowHeight, value))
        return;
    m_rowHeight = value;
    scheduleRebuild();
    emit layoutChanged();
}

void WaveformItem::setScrollOffset(double value)
{
    value = qMax(0.0, value);
    if (qFuzzyCompare(m_scrollOffset + 1.0, value + 1.0))
        return;
    m_scrollOffset = value;
    scheduleRebuild();
    emit layoutChanged();
}

void WaveformItem::setCursorTimeMs(qint64 value)
{
    if (m_cursorTime == value)
        return;
    m_cursorTime = value;
    scheduleRebuild();
    emit cursorChanged();
}

void WaveformItem::setSelectedChannel(int index)
{
    if (m_selected == index)
        return;
    m_selected = index;
    emit cursorChanged();
}

void WaveformItem::setShowGrid(bool value)
{
    if (m_showGrid == value)
        return;
    m_showGrid = value;
    scheduleRebuild();
    emit appearanceChanged();
}

void WaveformItem::setAutoScale(bool value)
{
    if (m_autoScale == value)
        return;
    m_autoScale = value;
    // 切换量程模式时清空缓存，避免沿用旧的纵向比例
    m_scales.clear();
    scheduleRebuild();
    emit appearanceChanged();
}

void WaveformItem::setWaveColor(const QColor &value)
{
    if (m_waveColor == value)
        return;
    m_waveColor = value;
    update();
    emit appearanceChanged();
}

void WaveformItem::setGridColor(const QColor &value)
{
    if (m_gridColor == value)
        return;
    m_gridColor = value;
    update();
    emit appearanceChanged();
}

void WaveformItem::setCursorColor(const QColor &value)
{
    if (m_cursorColor == value)
        return;
    m_cursorColor = value;
    update();
    emit appearanceChanged();
}

void WaveformItem::setSelectionColor(const QColor &value)
{
    if (m_selectionColor == value)
        return;
    m_selectionColor = value;
    update();
    emit appearanceChanged();
}

void WaveformItem::setSelectionFromMs(double value)
{
    const qint64 v = qint64(value);
    if (m_selectionFrom == v)
        return;
    m_selectionFrom = v;
    scheduleRebuild();
    emit selectionChanged();
}

void WaveformItem::setSelectionToMs(double value)
{
    const qint64 v = qint64(value);
    if (m_selectionTo == v)
        return;
    m_selectionTo = v;
    scheduleRebuild();
    emit selectionChanged();
}

double WaveformItem::contentHeight() const
{
    if (!m_model)
        return 0.0;
    return double(m_model->visibleCount()) * m_rowHeight;
}

int WaveformItem::channelAtY(double y) const
{
    if (!m_model || m_rowHeight <= 0.0)
        return -1;
    const double row = (y + m_scrollOffset) / m_rowHeight;
    const int visibleIndex = int(std::floor(row));
    if (visibleIndex < 0)
        return -1;

    int counter = -1;
    for (int i = 0; i < m_model->channelCount(); ++i) {
        if (!m_model->isVisible(i))
            continue;
        ++counter;
        if (counter == visibleIndex)
            return i;
    }
    return -1;
}

double WaveformItem::channelTop(int index) const
{
    if (!m_model)
        return -1.0;
    int counter = 0;
    for (int i = 0; i < m_model->channelCount(); ++i) {
        if (!m_model->isVisible(i))
            continue;
        if (i == index)
            return double(counter) * m_rowHeight - m_scrollOffset;
        ++counter;
    }
    return -1.0;
}

qint64 WaveformItem::timeAtX(double x) const
{
    const double w = width();
    if (w <= 0.0 || m_viewEnd <= m_viewStart)
        return m_viewStart;
    return m_viewStart + qint64(double(m_viewEnd - m_viewStart) * (x / w));
}

double WaveformItem::xForTime(qint64 ms) const
{
    if (m_viewEnd <= m_viewStart)
        return 0.0;
    return double(ms - m_viewStart) / double(m_viewEnd - m_viewStart) * width();
}

QVariantList WaveformItem::timeTicks() const
{
    QVariantList ticks;
    if (m_viewEnd <= m_viewStart || width() <= 0.0)
        return ticks;

    const qint64 span = m_viewEnd - m_viewStart;
    const qint64 step = niceStep(span, qMax(2.0, width() / 90.0));
    qint64 first = (m_viewStart / step) * step;
    if (first < m_viewStart)
        first += step;

    const QString format = span > 86400000 ? QStringLiteral("MM-dd HH:mm")
        : span > 3600000                    ? QStringLiteral("HH:mm")
        : span > 60000                      ? QStringLiteral("HH:mm:ss")
                                            : QStringLiteral("HH:mm:ss.zzz");

    for (qint64 t = first; t <= m_viewEnd; t += step) {
        QVariantMap tick;
        tick.insert(QStringLiteral("x"), xForTime(t));
        tick.insert(QStringLiteral("time"), double(t));
        tick.insert(QStringLiteral("label"),
                    QDateTime::fromMSecsSinceEpoch(t, Qt::UTC).toString(format));
        ticks.append(tick);
        if (ticks.size() > 64)
            break;
    }
    return ticks;
}

void WaveformItem::requestRepaint()
{
    scheduleRebuild();
}

void WaveformItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size())
        scheduleRebuild();
}

void WaveformItem::scheduleRebuild()
{
    m_dirty = true;
    rebuild();
    update();
}

double WaveformItem::scaleFor(int channel, int rowTop, const QVector<ColumnEnvelope> &env,
                              float *baseline)
{
    Q_UNUSED(rowTop)
    float maxAbs = 0.0f;
    *baseline = 0.0f;
    if (m_autoScale) {
        // 自动量程：先去均值让波形居中（直流偏移/基线漂移不再偏上偏下），
        // 再按去均值后的最大偏差缩放，小信号也看得清。
        // 均值用各像素列 (min+max)/2 的平均估计：对纯偏移精确，且无需逐样本遍历。
        double midSum = 0.0;
        int validCols = 0;
        for (const ColumnEnvelope &ce : env) {
            if (!ce.valid)
                continue;
            midSum += (double(ce.minValue) + double(ce.maxValue)) * 0.5;
            ++validCols;
        }
        if (validCols > 0)
            *baseline = float(midSum / validCols);
        for (const ColumnEnvelope &ce : env) {
            if (!ce.valid)
                continue;
            maxAbs = qMax(maxAbs, qMax(qAbs(ce.minValue - *baseline),
                                       qAbs(ce.maxValue - *baseline)));
        }
    } else if (m_model) {
        // 固定量程：基线固定为 0（保留绝对幅度语义），按缓冲区整体峰值缩放，
        // 缩放时间轴时波形高度保持稳定
        const SampleBuffer *buffer = m_model->buffer(channel);
        maxAbs = buffer ? buffer->peakAbs() : 0.0f;
    }
    const double gain = m_model ? m_model->channelInfo(channel).gain : 1.0;
    const double amplitude = m_rowHeight * 0.42;
    const double target = maxAbs > 0.0f ? amplitude / double(maxAbs) * gain : 0.0;

    double &cached = m_scales[channel];
    if (cached <= 0.0)
        cached = target;
    else if (target > cached)
        cached = target;                     // 幅值变大立即跟随
    else
        cached = cached * 0.88 + target * 0.12;  // 变小缓慢收敛，避免抖动
    return cached;
}

void WaveformItem::rebuild()
{
    QElapsedTimer timer;
    timer.start();

    PaintData paint;
    QVariantList scaleLabels;
    const double w = width();
    const double h = height();

    if (m_model && w > 1.0 && h > 1.0 && m_viewEnd > m_viewStart) {
        const int columns = qMax(1, int(w));
        const double rowH = qMax(6.0, m_rowHeight);
        const int total = m_model->channelCount();
        QVector<ColumnEnvelope> envelope;

        m_visibleCache.clear();
        double y = -m_scrollOffset;

        for (int i = 0; i < total; ++i) {
            if (!m_model->isVisible(i))
                continue;
            m_visibleCache.append(i);

            if (y >= h || y + rowH <= 0.0) {
                y += rowH;
                continue;
            }

            const double rowTop = y;
            const double rowBottom = y + rowH;
            const double center = rowTop + rowH * 0.5;

            paint.separators << QPointF(0, rowTop) << QPointF(w, rowTop);
            if (m_showGrid)
                paint.grid << QPointF(0, center) << QPointF(w, center);

            if (const SampleBuffer *buffer = m_model->buffer(i)) {
                if (!buffer->isEmpty()) {
                    buffer->envelope(m_viewStart, m_viewEnd, columns, envelope);
                    float baseline = 0.0f;
                    const double scale = scaleFor(i, int(rowTop), envelope, &baseline);
                    if (scale > 0.0) {
                        // 行上/下边界与中线对应的数值，供行覆盖层标注
                        const double half = rowH * 0.5 / scale;
                        QVariantMap label;
                        label.insert(QStringLiteral("index"), i);
                        label.insert(QStringLiteral("top"), double(baseline) + half);
                        label.insert(QStringLiteral("mid"), double(baseline));
                        label.insert(QStringLiteral("bottom"), double(baseline) - half);
                        scaleLabels.append(label);
                    }
                    const double topLimit = rowTop + 1.0;
                    const double bottomLimit = rowBottom - 1.0;

                    bool hasPrev = false;
                    float prevValue = 0.0f;

                    for (int col = 0; col < columns; ++col) {
                        const ColumnEnvelope &ce = envelope.at(col);
                        if (!ce.valid) {
                            hasPrev = false;
                            continue;
                        }
                        double yTop = center - (double(ce.maxValue) - baseline) * scale;
                        double yBottom = center - (double(ce.minValue) - baseline) * scale;
                        yTop = qBound(topLimit, yTop, bottomLimit);
                        yBottom = qBound(topLimit, yBottom, bottomLimit);
                        if (yBottom - yTop < 1.0)
                            yBottom = yTop + 1.0;

                        const double x = col + 0.5;
                        paint.wave << QPointF(x, yTop) << QPointF(x, yBottom);

                        if (hasPrev && col > 0) {
                            const double prevY = qBound(topLimit,
                                                        center - (double(prevValue) - baseline) * scale,
                                                        bottomLimit);
                            if (qAbs(prevY - yTop) > 1.5)
                                paint.wave << QPointF(x - 1.0, prevY) << QPointF(x, yTop);
                        }
                        prevValue = ce.lastValue;
                        hasPrev = true;
                    }
                }
            }
            y += rowH;
        }

        if (m_showGrid) {
            const QVariantList ticks = timeTicks();
            for (const QVariant &item : ticks) {
                const double x = item.toMap().value(QStringLiteral("x")).toDouble();
                paint.grid << QPointF(x, 0) << QPointF(x, h);
            }
        }

        if (m_cursorTime >= m_viewStart && m_cursorTime <= m_viewEnd) {
            const double x = xForTime(m_cursorTime);
            paint.cursor << QPointF(x, 0) << QPointF(x, h);
        }

        if (m_selectionFrom > 0 && m_selectionTo > 0
            && m_selectionFrom != m_selectionTo) {
            const qint64 a = qMin(m_selectionFrom, m_selectionTo);
            const qint64 b = qMax(m_selectionFrom, m_selectionTo);
            const double x1 = qBound(0.0, xForTime(a), w);
            const double x2 = qBound(0.0, xForTime(b), w);
            if (x2 - x1 > 1.0) {
                paint.selection = QRectF(x1, 0, x2 - x1, h);
                paint.hasSelection = true;
            }
        }
    }

    {
        const auto shared = m_shared;
        QMutexLocker locker(&shared->mutex);
        shared->data = paint;
    }
    m_dirty = false;
    m_rebuildCostMs = double(timer.nsecsElapsed()) / 1e6;
    if (m_scaleLabels != scaleLabels) {
        m_scaleLabels = scaleLabels;
        emit scaleLabelsChanged();
    }
    emit statsChanged();
}

QSGNode *WaveformItem::updatePaintNode(QSGNode *node, UpdatePaintNodeData *)
{
    QSGNode *root = node;
    if (!root) {
        root = new QSGNode;
        root->appendChildNode(createLayer(m_gridColor, QSGGeometry::DrawLines));
        root->appendChildNode(createLayer(m_waveColor, QSGGeometry::DrawLines));
        root->appendChildNode(createLayer(QColor(0x1E, 0x26, 0x33), QSGGeometry::DrawLines));
        root->appendChildNode(createLayer(m_cursorColor, QSGGeometry::DrawLines));
        root->appendChildNode(createLayer(m_selectionColor, QSGGeometry::DrawTriangleStrip));
    }

    // 先拿一份引用再加锁：即便 GUI 线程此刻正在析构 item，
    // 这块共享数据（含 mutex）也仍然有效
    const auto shared = m_shared;
    PaintData paint;
    {
        QMutexLocker locker(&shared->mutex);
        paint = shared->data;
    }

    applyLines(static_cast<QSGGeometryNode *>(root->childAtIndex(0)), paint.grid, m_gridColor);
    applyLines(static_cast<QSGGeometryNode *>(root->childAtIndex(1)), paint.wave, m_waveColor);
    applyLines(static_cast<QSGGeometryNode *>(root->childAtIndex(2)), paint.separators,
               QColor(0x1E, 0x26, 0x33));
    applyLines(static_cast<QSGGeometryNode *>(root->childAtIndex(3)), paint.cursor, m_cursorColor);
    applyStrip(static_cast<QSGGeometryNode *>(root->childAtIndex(4)),
               paint.hasSelection ? paint.selection : QRectF(), m_selectionColor);

    return root;
}

} // namespace sw
