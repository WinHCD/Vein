#include "app/AppController.h"

#include "app/AndroidStorage.h"
#include "app/SourceManager.h"
#include "core/SampleBuffer.h"
#include "core/TimeUtil.h"
#include "core/WaveformModel.h"
#include "format/WaveformReader.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <functional>

namespace sw {

namespace {
constexpr qint64 kMinSpanMs = 200;
constexpr qint64 kMaxSpanMs = 7LL * 24 * 3600 * 1000;
} // namespace

AppController::AppController(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<sw::SampleBlock>("sw::SampleBlock");
    qRegisterMetaType<QVector<sw::SampleBlock>>("QVector<sw::SampleBlock>");
    qRegisterMetaType<sw::ChannelInfo>("sw::ChannelInfo");
    qRegisterMetaType<QVector<sw::ChannelInfo>>("QVector<sw::ChannelInfo>");

    m_model = new WaveformModel(this);
    m_sources = new SourceManager(m_model, this);

    connect(m_model, &WaveformModel::dataUpdated, this, [this]() {
        ensureWindow();
        m_rowsDirty = true;
        refreshChannelRows();
        emit statsChanged();
    });
    connect(m_model, &WaveformModel::channelsReset, this, [this]() {
        m_rowsDirty = true;
        refreshChannelRows();
        emit statsChanged();
        emit channelRowsChanged();
    });
    connect(m_model, &WaveformModel::channelUpdated, this, [this]() {
        // 行标签里的采样率可能变化，标记脏即可；统计数字由 dataUpdated() 统一刷新，
        // 通道多时逐通道 emit statsChanged() 会变成 O(N²)
        m_rowsDirty = true;
    });

    connect(m_model, &WaveformModel::channelLimitHit, this, [this](int limit) {
        const QString text = QStringLiteral("通道数已达上限 %1，其余台站不再显示").arg(limit);
        setStatus(text);
        emit toast(text);
    });
    connect(m_sources, &SourceManager::errorRaised, this, [this](const QString &message) {
        setStatus(message);
        // 断网重连期间相同错误会反复上报，30 秒内同文只弹一次，避免 toast 刷屏
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (message == m_lastToastText && now - m_lastToastMs < 30000)
            return;
        m_lastToastText = message;
        m_lastToastMs = now;
        emit toast(message);
    });
    connect(m_sources, &SourceManager::sourceStatusChanged, this,
            [this](int, const QString &status) { setStatus(status); });

    m_followTimer = new QTimer(this);
    m_followTimer->setInterval(50);
    connect(m_followTimer, &QTimer::timeout, this, &AppController::tickFollow);
    m_followTimer->start();

    QSettings settings;
    m_rowHeight = settings.value(QStringLiteral("view/rowHeight"), 56.0).toDouble();
    m_autoScale = settings.value(QStringLiteral("view/autoScale"), false).toBool();
    m_fitSpanMs = settings.value(QStringLiteral("view/fitSpanMs"), 300000).toLongLong();
    m_fitChannels = settings.value(QStringLiteral("view/fitChannels"), 5).toInt();
    // 启动时不自动加载任何数据源，模拟源仍可在"数据源"里手动添加
}

AppController::~AppController()
{
    QSettings settings;
    settings.setValue(QStringLiteral("view/rowHeight"), m_rowHeight);
    settings.setValue(QStringLiteral("view/autoScale"), m_autoScale);
    // 不在析构里等数据源线程：SourceManager 的析构只做 quit + 200 ms 以内的等待
}

void AppController::setStatus(const QString &text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    emit statusChanged();
}

void AppController::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void AppController::setFollowLive(bool value)
{
    if (m_followLive == value)
        return;
    m_followLive = value;
    if (m_followLive)
        tickFollow();
    emit followLiveChanged();
}

void AppController::setSelectedChannel(int index)
{
    if (m_selected == index)
        return;
    m_selected = index;
    m_rowsDirty = true;
    emit selectedChanged();
    emit cursorChanged();
    refreshChannelRows();
}

void AppController::setRowHeight(double value)
{
    value = qBound(6.0, value, 480.0);
    m_fitLayout = false;   // 手动改行高后不再按「每页通道数」自动换算
    if (qFuzzyCompare(m_rowHeight, value))
        return;
    m_rowHeight = value;
    m_rowsDirty = true;
    emit rowHeightChanged();
    refreshChannelRows();
}

void AppController::setAutoScale(bool value)
{
    if (m_autoScale == value)
        return;
    m_autoScale = value;
    emit autoScaleChanged();
}

void AppController::setScrollOffset(double value)
{
    value = qMax(0.0, value);
    if (qFuzzyCompare(m_scrollOffset + 1.0, value + 1.0))
        return;
    m_scrollOffset = value;
    m_rowsDirty = true;
    emit scrollChanged();
    refreshChannelRows();
}

void AppController::setViewportHeight(double value)
{
    if (qFuzzyCompare(m_viewportHeight + 1.0, value + 1.0))
        return;
    m_viewportHeight = qMax(1.0, value);
    m_rowsDirty = true;
    emit viewportChanged();

    // 视口尺寸首次就绪时按「一页时间宽度 × 每页通道数」建立默认页面（5 分钟 / 5 通道），
    // 让应用打开即是用户设定的分页视图，不必先点「适配」
    if (!m_fitInitialized && m_viewportHeight > 1.0) {
        m_fitInitialized = true;
        m_fitLayout = true;
        setWindowSeconds(double(m_fitSpanMs) / 1000.0);
    }

    // 视口高度变化（首屏布局稳定、旋屏、桌面窗口缩放）都按每页通道数重算行高，
    // 保证「一页 N 个通道」始终刚好铺满，不会出现最后一行被裁掉
    if (m_fitLayout)
        applyFitLayout();

    refreshChannelRows();
}

void AppController::setViewportWidth(double value)
{
    if (qFuzzyCompare(m_viewportWidth + 1.0, value + 1.0))
        return;
    m_viewportWidth = qMax(1.0, value);
    emit viewportChanged();
}

void AppController::refreshViewLimits()
{
    if (m_viewEnd <= m_viewStart) {
        const qint64 span = m_viewEnd - m_viewStart;
        if (span <= 0) {
            m_viewStart = 0;
            m_viewEnd = 0;
        }
    }
}

void AppController::ensureWindow()
{
    const qint64 latest = m_model->latestMs();
    if (latest <= 0)
        return;
    const qint64 earliest = m_model->earliestMs();

    if (!m_windowInitialized || m_viewEnd <= m_viewStart) {
        // 分页视图下保持用户设定的一页宽度（默认 5 分钟）。原来是按「已有数据长度」自适应，
        // 于是 SeedLink 刚接入只有几十秒数据时，5 分钟窗口会被压成 1 分钟
        const qint64 span = (m_fitLayout && m_fitSpanMs > 0)
            ? m_fitSpanMs
            : qBound<qint64>(qint64(10000),
                             qMax<qint64>(latest - earliest, qint64(60000)),
                             qint64(300000));
        m_viewEnd = latest;
        m_viewStart = latest - span;
        m_windowInitialized = true;
        emit viewChanged();
        return;
    }

    if (m_followLive) {
        // 跟随视图的推进由 tickFollow() 独占（按真实时间滚动），这里不再按数据末端改窗口，
        // 否则数据每到达一次就把窗口拉回数据末端，产生来回抖动。
        return;
    }
}

void AppController::tickFollow()
{
    if (!m_followLive)
        return;
    const qint64 latest = m_model->latestMs();
    if (latest <= 0)
        return;
    const qint64 span = m_viewEnd > m_viewStart
        ? qMax<qint64>(1000, m_viewEnd - m_viewStart)
        : 300000;

    // 跟随以本机真实时间推进：数据没有更新时窗口也持续滚动，
    // 不再等下一个数据包才跳一次。每次至少前进一个像素列才刷新视图，
    // 既保持连续滚动，又不会以 20Hz 频率重建顶点。
    const qint64 columns = qMax<qint64>(1, qint64(qMax(1.0, m_viewportWidth)));
    const qint64 step = qMax<qint64>(16, span / columns);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    qint64 newEnd = qMax(now, latest);
    // 数据落后本机时钟超过 1 分钟视为停流（台站掉线/断网），
    // 窗口停在最后数据处，避免一直滚动成空白画面
    if (now - latest > 60000)
        newEnd = latest + step;
    newEnd -= newEnd % step;

    const qint64 newStart = newEnd - span;
    if (newEnd == m_viewEnd && newStart == m_viewStart)
        return;
    m_viewStart = newStart;
    m_viewEnd = newEnd;
    emit viewChanged();
}

QString AppController::windowLabel() const
{
    if (m_viewEnd <= m_viewStart)
        return QStringLiteral("等待数据");
    const double seconds = double(m_viewEnd - m_viewStart) / 1000.0;
    QString span;
    if (seconds < 60.0)
        span = QStringLiteral("%1 秒").arg(seconds, 0, 'g', 3);
    else if (seconds < 3600.0)
        span = QStringLiteral("%1 分钟").arg(seconds / 60.0, 0, 'g', 3);
    else
        span = QStringLiteral("%1 小时").arg(seconds / 3600.0, 0, 'g', 3);
    return QStringLiteral("%1 · %2 ~ %3 UTC")
        .arg(span, TimeUtil::clock(m_viewStart), TimeUtil::clock(m_viewEnd));
}

QString AppController::cursorLabel() const
{
    if (m_cursorTime <= 0)
        return QStringLiteral("点击波形设置游标");
    QString text = TimeUtil::iso(m_cursorTime);
    const int index = m_selected >= 0 ? m_selected : 0;
    if (const SampleBuffer *buffer = m_model->buffer(index)) {
        float value = 0.0f;
        if (buffer->valueAt(m_cursorTime, value))
            text += QStringLiteral("  %1 = %2 counts")
                        .arg(m_model->channelInfo(index).id.channel)
                        .arg(double(value), 0, 'f', 1);
    }
    return text;
}

QString AppController::selectedLabel() const
{
    if (m_selected < 0 || m_selected >= m_model->channelCount())
        return QStringLiteral("未选择通道");
    const ChannelInfo &info = m_model->channelInfo(m_selected);
    return QStringLiteral("%1 · %2 Hz").arg(info.id.toString()).arg(info.sampleRate, 0, 'g', 4);
}

QString AppController::stationInfo() const
{
    if (m_selected < 0 || m_selected >= m_model->channelCount())
        return QStringLiteral("请先选择通道");
    const ChannelInfo &info = m_model->channelInfo(m_selected);
    QStringList lines;
    lines << QStringLiteral("通道  %1").arg(info.id.toString());
    lines << QStringLiteral("采样率  %1 Hz").arg(info.sampleRate, 0, 'g', 6);
    lines << QStringLiteral("时间   %1 ~ %2").arg(TimeUtil::iso(info.startMs),
                                                   TimeUtil::clock(info.endMs));
    if (qAbs(info.latitude) > 0.0 || qAbs(info.longitude) > 0.0) {
        lines << QStringLiteral("位置   %1°, %2°, 高程 %3 m")
                     .arg(info.latitude, 0, 'f', 4)
                     .arg(info.longitude, 0, 'f', 4)
                     .arg(info.elevation, 0, 'f', 1);
    }
    if (info.azimuth != 0.0 || info.dip != 0.0) {
        lines << QStringLiteral("方位   %1° / 倾角 %2°")
                     .arg(info.azimuth, 0, 'f', 1)
                     .arg(info.dip, 0, 'f', 1);
    }
    if (info.scaleFactor > 0.0)
        lines << QStringLiteral("灵敏度 %1 counts/unit").arg(info.scaleFactor, 0, 'g', 6);
    else
        lines << QStringLiteral("灵敏度 未知（该数据源未提供响应信息）");
    if (!info.sensorDescription.isEmpty())
        lines << QStringLiteral("传感器 %1").arg(info.sensorDescription);
    if (!info.responseSummary.isEmpty())
        lines << QStringLiteral("数据   %1").arg(info.responseSummary);
    lines << QStringLiteral("显示增益 %1x（仅缩放显示，不改数据）").arg(info.gain, 0, 'f', 2);
    if (const SampleBuffer *buffer = m_model->buffer(m_selected)) {
        lines << QStringLiteral("缓存   %1 采样点 / %2 段")
                     .arg(buffer->sampleCount())
                     .arg(buffer->segmentCount());
    }
    return lines.join(QLatin1Char('\n'));
}

QString AppController::statsText() const
{
    const qint64 samples = m_model->totalSamples();
    const double memory = double(m_model->memoryBytes()) / (1024.0 * 1024.0);
    return QStringLiteral("通道 %1 · 采样 %2 · 内存 %3 MB")
        .arg(m_model->channelCount())
        .arg(samples)
        .arg(memory, 0, 'f', 1);
}

int AppController::channelCount() const
{
    return m_model->channelCount();
}

QVariantList AppController::channelRows() const
{
    return m_channelRows;
}

void AppController::refreshChannelRows()
{
    QVariantList rows;
    const int count = m_model->channelCount();
    int visibleIndex = 0;
    for (int i = 0; i < count; ++i) {
        if (!m_model->isVisible(i))
            continue;
        const double y = double(visibleIndex) * m_rowHeight - m_scrollOffset;
        ++visibleIndex;
        if (y + m_rowHeight < 0.0 || y > m_viewportHeight)
            continue;

        const ChannelInfo &info = m_model->channelInfo(i);
        QVariantMap row;
        row.insert(QStringLiteral("index"), i);
        row.insert(QStringLiteral("y"), y);
        row.insert(QStringLiteral("height"), m_rowHeight);
        row.insert(QStringLiteral("label"), QStringLiteral("%1 %2")
                                                 .arg(info.id.station, info.id.channel));
        row.insert(QStringLiteral("detail"),
                   QStringLiteral("%1%2 · %3Hz")
                       .arg(info.id.network,
                            info.id.location.isEmpty()
                                ? QString()
                                : QStringLiteral("·") + info.id.location,
                            QString::number(info.sampleRate, 'g', 3)));
        row.insert(QStringLiteral("selected"), i == m_selected);
        row.insert(QStringLiteral("gain"), info.gain);
        rows.append(row);
        if (rows.size() > 120)
            break;
    }
    m_channelRows = rows;
    emit channelRowsChanged();
}

QVariantList AppController::channelList() const
{
    QVariantList list;
    const int count = m_model->channelCount();
    for (int i = 0; i < count; ++i) {
        const ChannelInfo &info = m_model->channelInfo(i);
        QVariantMap item;
        item.insert(QStringLiteral("index"), i);
        item.insert(QStringLiteral("label"), info.id.toString());
        item.insert(QStringLiteral("rate"), info.sampleRate);
        item.insert(QStringLiteral("visible"), m_model->isVisible(i));
        item.insert(QStringLiteral("gain"), info.gain);
        item.insert(QStringLiteral("samples"), m_model->buffer(i) ? m_model->buffer(i)->sampleCount() : 0);
        list.append(item);
    }
    return list;
}

QVariantList AppController::sources() const
{
    QVariantList list;
    for (int i = 0; i < m_sources->count(); ++i) {
        QVariantMap item;
        item.insert(QStringLiteral("name"), m_sources->nameAt(i));
        item.insert(QStringLiteral("kind"), m_sources->kindAt(i));
        item.insert(QStringLiteral("status"), m_sources->statusAt(i));
        list.append(item);
    }
    return list;
}

QStringList AppController::supportedFileFilter() const
{
    return WaveformReader::supportedFilter();
}

QStringList AppController::localFileDirs() const
{
    QStringList dirs;
    dirs << writableWorkDir();
    dirs << publicWaveDirs();
    dirs << appStorageDir();
    dirs << QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    dirs.removeDuplicates();
    dirs.removeAll(QString());

    QStringList existing;
    for (const QString &path : std::as_const(dirs)) {
        if (QFileInfo::exists(path))
            existing << path;
    }
    return existing;
}

QVariantList AppController::localFiles() const
{
    const QStringList suffixes = {QStringLiteral("mseed"), QStringLiteral("miniseed"),
                                  QStringLiteral("seed"),  QStringLiteral("sac"),
                                  QStringLiteral("ms"),    QStringLiteral("seis")};
    QVariantList files;

    // 公共目录下常常再套一层业务目录（如 Documents/Vein/*.mseed），只扫顶层会漏，
    // 这里递归最多 3 层；同时限制总条数，避免把整个存储卡扫一遍。
    std::function<void(const QString &, int)> scan = [&](const QString &path, int depth) {
        if (files.size() >= 120)
            return;
        QDir dir(path);
        if (!dir.exists())
            return;
        const QFileInfoList entries = dir.entryInfoList(
            QDir::Files | QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot,
            QDir::DirsFirst | QDir::Time);
        for (const QFileInfo &info : entries) {
            if (files.size() >= 120)
                return;
            if (info.isDir()) {
                if (depth < 3)
                    scan(info.absoluteFilePath(), depth + 1);
                continue;
            }
            if (!suffixes.contains(info.suffix().toLower()))
                continue;
            QVariantMap item;
            item.insert(QStringLiteral("name"), info.fileName());
            item.insert(QStringLiteral("path"), info.absoluteFilePath());
            item.insert(QStringLiteral("size"),
                        QStringLiteral("%1 KB").arg(qMax<qint64>(1, info.size() / 1024)));
            files.append(item);
        }
    };

    for (const QString &path : localFileDirs())
        scan(path, 0);
    return files;
}

void AppController::notify(const QString &message)
{
    emit toast(message);
}

QString AppController::addSource(const QVariantMap &params)
{
    SourceConfig config;
    const QString kind = params.value(QStringLiteral("kind"), QStringLiteral("fdsn")).toString();

    if (kind == QLatin1String("demo")) {
        config.kind = SourceKind::Demo;
        config.name = params.value(QStringLiteral("name"), QStringLiteral("模拟源")).toString();
        config.demoChannels = params.value(QStringLiteral("channels"), 12).toInt();
        config.durationSeconds = params.value(QStringLiteral("duration"), 300).toInt();
    } else if (kind == QLatin1String("seedlink")) {
        config.kind = SourceKind::SeedLink;
        config.endpoint = params.value(QStringLiteral("endpoint")).toString();
        if (config.endpoint.isEmpty())
            config.endpoint = QStringLiteral("rtserve.earthscope.org:18000");
        config.name = params.value(QStringLiteral("name")).toString();
        if (config.name.isEmpty())
            config.name = QStringLiteral("SeedLink %1").arg(config.endpoint);
    } else if (kind == QLatin1String("ews")) {
        config.kind = SourceKind::Earthworm;
        config.endpoint = params.value(QStringLiteral("endpoint")).toString();
        if (config.endpoint.isEmpty())
            config.endpoint = QStringLiteral("127.0.0.1:16022");
        config.name = params.value(QStringLiteral("name")).toString();
        if (config.name.isEmpty())
            config.name = QStringLiteral("EWS %1").arg(config.endpoint);
    } else if (kind == QLatin1String("wws")) {
        config.kind = SourceKind::Wws;
        config.endpoint = params.value(QStringLiteral("endpoint")).toString();
        if (config.endpoint.isEmpty())
            config.endpoint = QStringLiteral("https://www.iris.washington.edu");
        config.name = params.value(QStringLiteral("name")).toString();
        if (config.name.isEmpty())
            config.name = QStringLiteral("WWS %1").arg(config.endpoint);
    } else if (kind == QLatin1String("file")) {
        config.kind = SourceKind::LocalFile;
        config.files = params.value(QStringLiteral("files")).toStringList();
        config.name = QStringLiteral("本地文件 (%1)").arg(config.files.size());
        if (config.files.isEmpty())
            return QStringLiteral("未选择文件");
    } else {
        config.kind = SourceKind::FdsnWs;
        config.endpoint = params.value(QStringLiteral("endpoint")).toString();
        if (config.endpoint.isEmpty())
            config.endpoint = QStringLiteral("https://service.earthscope.org");
        config.name = params.value(QStringLiteral("name")).toString();
        if (config.name.isEmpty())
            config.name = QStringLiteral("FDSNWS %1").arg(config.endpoint);
    }

    if (config.kind != SourceKind::Demo && config.kind != SourceKind::LocalFile) {
        config.network = params.value(QStringLiteral("network"), QStringLiteral("*")).toString();
        config.station = params.value(QStringLiteral("station"), QStringLiteral("*")).toString();
        config.location = params.value(QStringLiteral("location"), QStringLiteral("*")).toString();
        config.channel = params.value(QStringLiteral("channel"), QStringLiteral("BH?")).toString();
        config.durationSeconds = params.value(QStringLiteral("duration"), 600).toInt();
        config.refreshSeconds = params.value(QStringLiteral("refresh"), 5).toInt();
        config.realtime = true;
    }

    if (config.kind == SourceKind::SeedLink)
        config.channel = params.value(QStringLiteral("channel"), QStringLiteral("BHZ")).toString();

    // 同一数据源重复添加时复用既有连接，避免重复占用网络与内存
    const QString sourceKey = QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                                  .arg(int(config.kind))
                                  .arg(config.endpoint, config.network, config.station,
                                       config.location, config.channel)
                                  .arg(config.demoChannels);
    if (m_sourceKeys.contains(sourceKey))
        return QStringLiteral("该数据源已在运行，直接复用现有连接");
    m_sourceKeys.insert(sourceKey);

    // 同一服务器上的不同台站共用一条连接，只追加订阅
    if (config.kind != SourceKind::Demo && config.kind != SourceKind::LocalFile
        && m_sources->reuseConnection(config)) {
        return QStringLiteral("已复用同一服务器的连接，追加订阅 %1")
            .arg(config.station.isEmpty() ? config.name : config.station);
    }

    if (!m_sources->addSource(config))
        return QStringLiteral("数据源创建失败");

    m_windowInitialized = false;
    setFollowLive(true);
    setStatus(QStringLiteral("已添加数据源 %1").arg(config.name));
    emit toast(QStringLiteral("已添加 %1").arg(config.name));
    return QString();
}

void AppController::clearAll()
{
    // 数据源要真正停止并移除，否则后续新增的数据源会复用「已停止」的连接而连不上
    m_sources->removeAll();
    m_sourceKeys.clear();
    m_model->clear();
    m_selected = -1;
    m_cursorTime = 0;
    m_selectionFrom = 0;
    m_selectionTo = 0;
    m_scrollOffset = 0.0;
    m_windowInitialized = false;
    m_viewStart = 0;
    m_viewEnd = 0;
    refreshChannelRows();
    emit viewChanged();
    emit cursorChanged();
    emit selectionChanged();
    emit selectedChanged();
    emit statsChanged();
    emit scrollChanged();
    setStatus(QStringLiteral("已清空数据源与波形"));
}

void AppController::panRatio(double fraction)
{
    if (m_viewEnd <= m_viewStart || qFuzzyIsNull(fraction))
        return;
    const qint64 span = m_viewEnd - m_viewStart;
    const qint64 shift = qint64(double(span) * fraction);
    const qint64 earliest = m_model->earliestMs();
    const qint64 latest = m_model->latestMs();

    qint64 start = m_viewStart - shift;
    qint64 end = m_viewEnd - shift;
    if (earliest > 0 && latest > earliest) {
        if (start < earliest - span)
            start = earliest - span;
        if (end > latest + span)
            end = latest + span;
    }
    m_viewStart = start;
    m_viewEnd = end;
    if (m_followLive && end < latest - qint64(span * 0.02))
        setFollowLive(false);
    emit viewChanged();
}

void AppController::zoomBy(double factor, double anchorRatio)
{
    if (m_viewEnd <= m_viewStart || factor <= 0.0)
        return;
    const qint64 span = m_viewEnd - m_viewStart;
    const double ratio = qBound(0.0, anchorRatio, 1.0);
    const qint64 anchor = m_viewStart + qint64(double(span) * ratio);
    qint64 newSpan = qint64(double(span) / factor);
    newSpan = qBound(kMinSpanMs, newSpan, kMaxSpanMs);

    m_viewStart = anchor - qint64(double(newSpan) * ratio);
    m_viewEnd = m_viewStart + newSpan;
    if (factor < 1.0 && m_followLive) {
        // 缩小时保持跟随
        const qint64 latest = m_model->latestMs();
        if (latest > 0) {
            m_viewEnd = latest;
            m_viewStart = latest - newSpan;
        }
    }
    emit viewChanged();
}

void AppController::setWindowSeconds(double seconds)
{
    const qint64 span = qBound(kMinSpanMs, qint64(seconds * 1000.0), kMaxSpanMs);
    if (m_followLive) {
        const qint64 latest = m_model->latestMs();
        m_viewEnd = latest > 0 ? latest : QDateTime::currentMSecsSinceEpoch();
        m_viewStart = m_viewEnd - span;
    } else {
        const qint64 center = (m_viewStart + m_viewEnd) / 2;
        m_viewStart = center - span / 2;
        m_viewEnd = m_viewStart + span;
    }
    emit viewChanged();
}

void AppController::fitAll()
{
    const qint64 earliest = m_model->earliestMs();
    const qint64 latest = m_model->latestMs();
    if (latest <= earliest) {
        emit toast(QStringLiteral("暂无数据"));
        return;
    }
    m_viewStart = earliest;
    m_viewEnd = qMax(latest, earliest + 5000);
    setFollowLive(false);
    emit viewChanged();
}

void AppController::applyFit(double spanSeconds, int channelsPerPage)
{
    m_fitSpanMs = qBound(kMinSpanMs, qint64(spanSeconds * 1000.0), kMaxSpanMs);
    m_fitChannels = qBound(1, channelsPerPage, 200);
    m_fitLayout = true;

    QSettings settings;
    settings.setValue(QStringLiteral("view/fitSpanMs"), m_fitSpanMs);
    settings.setValue(QStringLiteral("view/fitChannels"), m_fitChannels);

    setWindowSeconds(double(m_fitSpanMs) / 1000.0);
    applyFitLayout();
    setScrollOffset(0.0);
}

void AppController::applyFitLayout()
{
    if (m_fitChannels <= 0 || m_viewportHeight <= 1.0)
        return;

    const double target = qBound(6.0, m_viewportHeight / double(m_fitChannels), 480.0);
    if (!qFuzzyCompare(target, m_rowHeight)) {
        m_rowHeight = target;
        m_rowsDirty = true;
        emit rowHeightChanged();
    }

    // 视口变高后原滚动位置可能越过内容尾部，夹住避免出现空白页
    const double content = double(m_model->visibleCount()) * m_rowHeight;
    const double maxOffset = qMax(0.0, content - m_viewportHeight);
    if (m_scrollOffset > maxOffset) {
        m_scrollOffset = maxOffset;
        emit scrollChanged();
    }
}

double AppController::fitSpanSeconds() const
{
    return double(m_fitSpanMs) / 1000.0;
}

int AppController::fitChannelsPerPage() const
{
    return m_fitChannels;
}

void AppController::resetCursor()
{
    m_cursorTime = 0;
    emit cursorChanged();
}

void AppController::setCursorRatio(double ratio)
{
    if (m_viewEnd <= m_viewStart)
        return;
    m_cursorTime = m_viewStart + qint64(double(m_viewEnd - m_viewStart) * qBound(0.0, ratio, 1.0));
    emit cursorChanged();
}

void AppController::scrollChannels(double deltaPixels)
{
    const double content = double(m_model->visibleCount()) * m_rowHeight;
    const double maxOffset = qMax(0.0, content - m_viewportHeight);
    setScrollOffset(qBound(0.0, m_scrollOffset - deltaPixels, maxOffset));
}

void AppController::setSelectionRatio(double fromRatio, double toRatio)
{
    if (m_viewEnd <= m_viewStart)
        return;
    const double span = double(m_viewEnd - m_viewStart);
    m_selectionFrom = m_viewStart + qint64(span * qBound(0.0, fromRatio, 1.0));
    m_selectionTo = m_viewStart + qint64(span * qBound(0.0, toRatio, 1.0));
    emit selectionChanged();
}

void AppController::clearSelection()
{
    m_selectionFrom = 0;
    m_selectionTo = 0;
    emit selectionChanged();
}

void AppController::selectChannelAtY(double y)
{
    const int visibleCount = m_model->visibleCount();
    if (visibleCount == 0 || m_rowHeight <= 0.0) {
        setSelectedChannel(-1);
        return;
    }
    const int row = int((y + m_scrollOffset) / m_rowHeight);
    int counter = 0;
    for (int i = 0; i < m_model->channelCount(); ++i) {
        if (!m_model->isVisible(i))
            continue;
        if (counter == row) {
            setSelectedChannel(i);
            return;
        }
        ++counter;
    }
    setSelectedChannel(-1);
}

void AppController::setChannelVisible(int index, bool visible)
{
    m_model->setVisible(index, visible);
    m_rowsDirty = true;
    refreshChannelRows();
}

void AppController::setChannelGain(int index, double gain)
{
    m_model->setGain(index, qBound(0.05, gain, 20.0));
}

void AppController::setAllChannelsVisible(bool visible)
{
    m_model->setAllVisible(visible);
    refreshChannelRows();
}

void AppController::fitRowsToViewport()
{
    const int count = qMax(1, m_model->visibleCount());
    const double height = qBound(10.0, m_viewportHeight / double(count), 220.0);
    setRowHeight(height);
    setScrollOffset(0.0);
}

QString AppController::defaultExportDir() const
{
    return writableWorkDir();
}

QString AppController::workDirPath() const
{
    return writableWorkDir();
}

bool AppController::publicStorageGranted() const
{
    return hasPublicStorageAccess();
}

void AppController::requestStorageAccess()
{
    if (hasPublicStorageAccess()) {
        notify(QStringLiteral("已具备公共目录访问权限"));
        return;
    }
    if (requestPublicStorageAccess())
        notify(QStringLiteral("请在系统设置中允许「所有文件访问」，返回后即可读写 Documents"));
    else
        notify(QStringLiteral("该机型不支持直接跳转，请到 系统设置 → 应用 → Vein → 权限 中开启"));
}

QString AppController::suggestedFileName(const QString &format) const
{
    const QString stamp = TimeUtil::compact(QDateTime::currentMSecsSinceEpoch());
    if (format == QLatin1String("csv"))
        return QStringLiteral("Vein_%1.csv").arg(stamp);
    if (format == QLatin1String("sac"))
        return QStringLiteral("Vein_%1_sac").arg(stamp);
    return QStringLiteral("Vein_%1.mseed").arg(stamp);
}

QVector<ExportTrace> AppController::collectTraces(bool selectionOnly) const
{
    qint64 t0 = m_viewStart;
    qint64 t1 = m_viewEnd;
    if (selectionOnly && m_selectionFrom > 0 && m_selectionTo > 0
        && m_selectionFrom != m_selectionTo) {
        t0 = qMin(m_selectionFrom, m_selectionTo);
        t1 = qMax(m_selectionFrom, m_selectionTo);
    }

    QVector<ExportTrace> traces;
    for (int i = 0; i < m_model->channelCount(); ++i) {
        if (!m_model->isVisible(i))
            continue;
        const SampleBuffer *buffer = m_model->buffer(i);
        if (!buffer || buffer->isEmpty())
            continue;
        const QVector<SampleBlock> blocks = buffer->collect(t0, t1);
        if (blocks.isEmpty())
            continue;

        const ChannelInfo &info = m_model->channelInfo(i);
        ExportTrace trace = ExportService::merge(info.id, info.sampleRate, blocks, info);
        if (!trace.samples.isEmpty())
            traces.append(trace);
    }
    return traces;
}

QString AppController::exportData(const QString &format, const QString &targetPath,
                                  bool selectionOnly)
{
    setBusy(true);
    const QVector<ExportTrace> traces = collectTraces(selectionOnly);
    if (traces.isEmpty()) {
        setBusy(false);
        return QStringLiteral("当前时间窗内没有可导出的数据");
    }

    QString path = targetPath.trimmed();
    if (path.isEmpty())
        path = QDir(defaultExportDir()).filePath(suggestedFileName(format));

    QDir dir = QFileInfo(path).dir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        setBusy(false);
        return QStringLiteral("无法创建导出目录 %1").arg(dir.absolutePath());
    }

    QString error;
    bool ok = false;
    if (format == QLatin1String("csv")) {
        ok = ExportService::writeCsv(path, traces, &error);
    } else if (format == QLatin1String("sac")) {
        ok = ExportService::writeSac(path, traces, &error);
    } else {
        if (!path.endsWith(QLatin1String(".mseed"), Qt::CaseInsensitive)
            && !path.endsWith(QLatin1String(".seed"), Qt::CaseInsensitive)) {
            path += QStringLiteral(".mseed");
        }
        ok = ExportService::writeMiniSeed(path, traces, &error);
    }

    setBusy(false);
    if (!ok)
        return QStringLiteral("导出失败：%1").arg(error);

    const QString message = QStringLiteral("已导出 %1 个通道 → %2").arg(traces.size()).arg(path);
    emit toast(message);
    return message;
}

} // namespace sw
