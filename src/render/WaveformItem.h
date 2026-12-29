#pragma once

#include "core/Types.h"

#include <QColor>
#include <QHash>
#include <QMutex>
#include <QPointF>
#include <QQuickItem>
#include <QVariantList>
#include <QVector>

#include <memory>

namespace sw {

class WaveformModel;

/**
 * 高性能多通道波形渲染项（Qt Quick Scene Graph）。
 *
 * 设计要点：
 *  1. 数据 -> 像素包络在 GUI 线程完成（每像素列 min/max，抽样上限 96 点），
 *     渲染线程仅做顶点上传，避免在渲染线程触碰业务数据；
 *  2. 每个 channel 按行绘制 GL_LINES，100+ 通道仍保持单次 draw call/图层；
 *  3. 视窗、行高、滚动偏移变化时才重建顶点，并做 30fps 合并；
 *  4. 时间刻度、零线、通道分隔线、游标、选区一次性合批。
 */
class WaveformItem : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(sw::WaveformModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(qint64 viewStartMs READ viewStartMs WRITE setViewStartMs NOTIFY viewChanged)
    Q_PROPERTY(qint64 viewEndMs READ viewEndMs WRITE setViewEndMs NOTIFY viewChanged)
    Q_PROPERTY(double rowHeight READ rowHeight WRITE setRowHeight NOTIFY layoutChanged)
    Q_PROPERTY(double scrollOffset READ scrollOffset WRITE setScrollOffset NOTIFY layoutChanged)
    Q_PROPERTY(qint64 cursorTimeMs READ cursorTimeMs WRITE setCursorTimeMs NOTIFY cursorChanged)
    Q_PROPERTY(int selectedChannel READ selectedChannel WRITE setSelectedChannel NOTIFY cursorChanged)
    Q_PROPERTY(bool showGrid READ showGrid WRITE setShowGrid NOTIFY appearanceChanged)
    Q_PROPERTY(bool autoScale READ autoScale WRITE setAutoScale NOTIFY appearanceChanged)
    Q_PROPERTY(QColor waveColor READ waveColor WRITE setWaveColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor gridColor READ gridColor WRITE setGridColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor cursorColor READ cursorColor WRITE setCursorColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor selectionColor READ selectionColor WRITE setSelectionColor NOTIFY appearanceChanged)
    Q_PROPERTY(double selectionFromMs READ selectionFromMs WRITE setSelectionFromMs
                   NOTIFY selectionChanged)
    Q_PROPERTY(double selectionToMs READ selectionToMs WRITE setSelectionToMs NOTIFY selectionChanged)
    Q_PROPERTY(double rebuildCostMs READ rebuildCostMs NOTIFY statsChanged)
    // 每个可见行的量程标注：{index, top, mid, bottom}，随重建更新
    Q_PROPERTY(QVariantList scaleLabels READ scaleLabels NOTIFY scaleLabelsChanged)

public:
    explicit WaveformItem(QQuickItem *parent = nullptr);

    WaveformModel *model() const { return m_model; }
    void setModel(WaveformModel *model);

    qint64 viewStartMs() const { return m_viewStart; }
    void setViewStartMs(qint64 value);
    qint64 viewEndMs() const { return m_viewEnd; }
    void setViewEndMs(qint64 value);

    double rowHeight() const { return m_rowHeight; }
    void setRowHeight(double value);
    double scrollOffset() const { return m_scrollOffset; }
    void setScrollOffset(double value);

    qint64 cursorTimeMs() const { return m_cursorTime; }
    void setCursorTimeMs(qint64 value);
    int selectedChannel() const { return m_selected; }
    void setSelectedChannel(int index);

    bool showGrid() const { return m_showGrid; }
    void setShowGrid(bool value);
    bool autoScale() const { return m_autoScale; }
    void setAutoScale(bool value);
    QColor waveColor() const { return m_waveColor; }
    void setWaveColor(const QColor &value);
    QColor gridColor() const { return m_gridColor; }
    void setGridColor(const QColor &value);
    QColor cursorColor() const { return m_cursorColor; }
    void setCursorColor(const QColor &value);
    QColor selectionColor() const { return m_selectionColor; }
    void setSelectionColor(const QColor &value);

    double selectionFromMs() const { return double(m_selectionFrom); }
    void setSelectionFromMs(double value);
    double selectionToMs() const { return double(m_selectionTo); }
    void setSelectionToMs(double value);

    double rebuildCostMs() const { return m_rebuildCostMs; }
    QVariantList scaleLabels() const { return m_scaleLabels; }

    Q_INVOKABLE int channelAtY(double y) const;
    Q_INVOKABLE double channelTop(int index) const;
    Q_INVOKABLE qint64 timeAtX(double x) const;
    Q_INVOKABLE double xForTime(qint64 ms) const;
    Q_INVOKABLE QVariantList timeTicks() const;
    Q_INVOKABLE double contentHeight() const;
    Q_INVOKABLE void requestRepaint();

signals:
    void modelChanged();
    void viewChanged();
    void layoutChanged();
    void cursorChanged();
    void appearanceChanged();
    void selectionChanged();
    void statsChanged();
    void scaleLabelsChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *data) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    struct PaintData
    {
        QVector<QPointF> grid;
        QVector<QPointF> wave;
        QVector<QPointF> separators;
        QVector<QPointF> cursor;
        QRectF selection;
        bool hasSelection = false;
    };

    // 跨线程绘制数据：GUI 线程写、渲染线程读。用 shared_ptr 持有，
    // 渲染线程先取一份引用再加锁，这样即使 item 先被析构，
    // mutex 也不会在使用过程中被销毁（Android 上直接 FORTIFY abort：
    // pthread_mutex_lock called on a destroyed mutex，退出时必崩）
    struct SharedPaint
    {
        QMutex mutex;
        PaintData data;
    };

    void scheduleRebuild();
    void rebuild();
    double scaleFor(int channel, int rowTop, const QVector<ColumnEnvelope> &env,
                    float *baseline);

    WaveformModel *m_model = nullptr;

    qint64 m_viewStart = 0;
    qint64 m_viewEnd = 0;
    double m_rowHeight = 64.0;
    bool m_autoScale = false;
    double m_scrollOffset = 0.0;
    qint64 m_cursorTime = 0;
    int m_selected = -1;
    bool m_showGrid = true;

    QColor m_waveColor{0x4F, 0xD1, 0xC5};
    QColor m_gridColor{0x2A, 0x33, 0x40};
    QColor m_cursorColor{0xFF, 0xB4, 0x4D};
    QColor m_selectionColor{0x3D, 0x8B, 0xFD, 0x55};

    qint64 m_selectionFrom = 0;
    qint64 m_selectionTo = 0;

    std::shared_ptr<SharedPaint> m_shared = std::make_shared<SharedPaint>();
    bool m_dirty = true;
    bool m_layoutDirty = true;
    double m_rebuildCostMs = 0.0;
    QHash<int, double> m_scales;
    QVariantList m_scaleLabels;
    mutable QVector<int> m_visibleCache;
    mutable bool m_visibleDirty = true;
};

} // namespace sw
