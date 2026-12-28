#pragma once

#include "core/Types.h"
#include "core/WaveformModel.h"
#include "storage/ExportService.h"

#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

class QTimer;

namespace sw {

class SourceManager;

/**
 * 交互控制层（QML 门面）。
 *
 * 负责：视图时间窗、跟随实时、行高/滚动、游标与选区、通道显隐与增益、
 * 数据源增删、数据导出，并把结果整理成 QML 直接可渲染的格式。
 * 所有渲染与数据细节都封装在 model / render 层，本类不直接绘制。
 */
class AppController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(sw::WaveformModel *model READ model CONSTANT)
    Q_PROPERTY(qint64 viewStartMs READ viewStartMs NOTIFY viewChanged)
    Q_PROPERTY(qint64 viewEndMs READ viewEndMs NOTIFY viewChanged)
    Q_PROPERTY(bool followLive READ followLive WRITE setFollowLive NOTIFY followLiveChanged)
    Q_PROPERTY(qint64 cursorTimeMs READ cursorTimeMs NOTIFY cursorChanged)
    Q_PROPERTY(QString cursorLabel READ cursorLabel NOTIFY cursorChanged)
    Q_PROPERTY(int selectedChannel READ selectedChannel WRITE setSelectedChannel
                   NOTIFY selectedChanged)
    Q_PROPERTY(QString selectedLabel READ selectedLabel NOTIFY selectedChanged)
    Q_PROPERTY(QString stationInfo READ stationInfo NOTIFY selectedChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString statsText READ statsText NOTIFY statsChanged)
    Q_PROPERTY(int channelCount READ channelCount NOTIFY statsChanged)
    Q_PROPERTY(QVariantList channelRows READ channelRows NOTIFY channelRowsChanged)
    Q_PROPERTY(double rowHeight READ rowHeight WRITE setRowHeight NOTIFY rowHeightChanged)
    Q_PROPERTY(bool autoScale READ autoScale WRITE setAutoScale NOTIFY autoScaleChanged)
    Q_PROPERTY(double scrollOffset READ scrollOffset WRITE setScrollOffset NOTIFY scrollChanged)
    Q_PROPERTY(double viewportHeight READ viewportHeight WRITE setViewportHeight
                   NOTIFY viewportChanged)
    Q_PROPERTY(double viewportWidth READ viewportWidth WRITE setViewportWidth
                   NOTIFY viewportChanged)
    Q_PROPERTY(qint64 selectionFromMs READ selectionFromMs NOTIFY selectionChanged)
    Q_PROPERTY(qint64 selectionToMs READ selectionToMs NOTIFY selectionChanged)
    Q_PROPERTY(QString windowLabel READ windowLabel NOTIFY viewChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    WaveformModel *model() const { return m_model; }

    qint64 viewStartMs() const { return m_viewStart; }
    qint64 viewEndMs() const { return m_viewEnd; }
    bool followLive() const { return m_followLive; }
    void setFollowLive(bool value);
    qint64 cursorTimeMs() const { return m_cursorTime; }
    QString cursorLabel() const;
    int selectedChannel() const { return m_selected; }
    void setSelectedChannel(int index);
    QString selectedLabel() const;
    QString stationInfo() const;
    QString statusText() const { return m_statusText; }
    QString statsText() const;
    int channelCount() const;
    QVariantList channelRows() const;
    double rowHeight() const { return m_rowHeight; }
    void setRowHeight(double value);
    bool autoScale() const { return m_autoScale; }
    void setAutoScale(bool value);
    double scrollOffset() const { return m_scrollOffset; }
    void setScrollOffset(double value);
    double viewportHeight() const { return m_viewportHeight; }
    void setViewportHeight(double value);
    double viewportWidth() const { return m_viewportWidth; }
    void setViewportWidth(double value);
    qint64 selectionFromMs() const { return m_selectionFrom; }
    qint64 selectionToMs() const { return m_selectionTo; }
    QString windowLabel() const;
    bool busy() const { return m_busy; }

    // ---- 数据源 ----
    Q_INVOKABLE QString addSource(const QVariantMap &params);
    Q_INVOKABLE void clearAll();
    Q_INVOKABLE QVariantList sources() const;
    Q_INVOKABLE QStringList supportedFileFilter() const;
    Q_INVOKABLE QVariantList localFiles() const;
    /// 本地文件扫描覆盖的目录（仅在磁盘上存在的），用于界面提示排查
    Q_INVOKABLE QStringList localFileDirs() const;
    Q_INVOKABLE void notify(const QString &message);

    // ---- 视图交互 ----
    Q_INVOKABLE void panRatio(double fraction);
    Q_INVOKABLE void zoomBy(double factor, double anchorRatio);
    Q_INVOKABLE void setWindowSeconds(double seconds);
    Q_INVOKABLE void fitAll();
    /// 适配：一页显示 spanSeconds 秒、channelsPerPage 个通道（默认 5 分钟 / 5 通道）
    Q_INVOKABLE void applyFit(double spanSeconds, int channelsPerPage);
    Q_INVOKABLE double fitSpanSeconds() const;
    Q_INVOKABLE int fitChannelsPerPage() const;
    Q_INVOKABLE void resetCursor();
    Q_INVOKABLE void setCursorRatio(double ratio);
    Q_INVOKABLE void scrollChannels(double deltaPixels);
    Q_INVOKABLE void setSelectionRatio(double fromRatio, double toRatio);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectChannelAtY(double y);

    // ---- 通道 ----
    Q_INVOKABLE QVariantList channelList() const;
    Q_INVOKABLE void setChannelVisible(int index, bool visible);
    Q_INVOKABLE void setChannelGain(int index, double gain);
    Q_INVOKABLE void setAllChannelsVisible(bool visible);
    Q_INVOKABLE void fitRowsToViewport();

    // ---- 导出 ----
    Q_INVOKABLE QString defaultExportDir() const;
    Q_INVOKABLE QString exportData(const QString &format, const QString &targetPath,
                                   bool selectionOnly);
    Q_INVOKABLE QString suggestedFileName(const QString &format) const;

    // ---- 存储权限 / 工作目录 ----
    /// 波形文件工作目录（公共 Documents 无权限时自动落到应用专属目录，无需权限）
    Q_INVOKABLE QString workDirPath() const;
    /// 是否已能读写公共 Documents
    Q_INVOKABLE bool publicStorageGranted() const;
    /// 申请「所有文件访问」（Android 11+ 跳系统设置）
    Q_INVOKABLE void requestStorageAccess();

signals:
    void viewChanged();
    void followLiveChanged();
    void cursorChanged();
    void selectedChanged();
    void statusChanged();
    void statsChanged();
    void channelRowsChanged();
    void rowHeightChanged();
    void autoScaleChanged();
    void scrollChanged();
    void viewportChanged();
    void selectionChanged();
    void busyChanged();
    void toast(const QString &message);

private:
    void tickFollow();
    void refreshViewLimits();
    void ensureWindow();
    void refreshChannelRows();
    void applyFitLayout();
    void setStatus(const QString &text);
    void setBusy(bool busy);
    QVector<ExportTrace> collectTraces(bool selectionOnly) const;

    WaveformModel *m_model = nullptr;
    SourceManager *m_sources = nullptr;
    QTimer *m_followTimer = nullptr;

    qint64 m_viewStart = 0;
    qint64 m_viewEnd = 0;
    bool m_followLive = true;
    qint64 m_cursorTime = 0;
    int m_selected = -1;
    QString m_statusText;
    QString m_lastToastText;
    qint64 m_lastToastMs = 0;
    double m_rowHeight = 56.0;
    qint64 m_fitSpanMs = 300000;
    int m_fitChannels = 5;
    bool m_fitInitialized = false;
    bool m_fitLayout = false;
    bool m_autoScale = false;
    double m_scrollOffset = 0.0;
    double m_viewportHeight = 600.0;
    double m_viewportWidth = 360.0;
    qint64 m_selectionFrom = 0;
    qint64 m_selectionTo = 0;
    bool m_busy = false;
    bool m_windowInitialized = false;
    QVariantList m_channelRows;
    QSet<QString> m_sourceKeys;
    bool m_rowsDirty = true;
};

} // namespace sw
