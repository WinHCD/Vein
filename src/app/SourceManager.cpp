#include "app/SourceManager.h"

#include "core/WaveformModel.h"
#include "data/DemoSource.h"
#include "data/EwsSource.h"
#include "data/FdsnWsSource.h"
#include "data/HttpWaveSource.h"
#include "data/IDataSource.h"
#include "data/LocalFileSource.h"
#include "data/SeedLinkSource.h"
#include "data/WwsSource.h"

#include <QThread>

namespace sw {

namespace {
/// 归一化 SeedLink 端点，使 "rtserve.earthscope.org" 与
/// "rtserve.earthscope.org:18000" 被视为同一台服务器
QString normalizeEndpoint(const QString &endpoint)
{
    QString text = endpoint.trimmed().toLower();
    const int scheme = text.indexOf(QStringLiteral("://"));
    if (scheme >= 0)
        text = text.mid(scheme + 3);
    while (text.endsWith(QLatin1Char('/')))
        text.chop(1);
    if (text.endsWith(QStringLiteral(":18000")))
        text.chop(6);
    return text;
}
} // namespace

SourceManager::SourceManager(WaveformModel *model, QObject *parent)
    : QObject(parent)
    , m_model(model)
{
}

SourceManager::~SourceManager()
{
    stopAll();
    for (Entry &entry : m_entries) {
        if (entry.thread) {
            entry.thread->quit();
            entry.thread->wait(3000);
        }
    }
}

IDataSource *SourceManager::createSource(const SourceConfig &config)
{
    switch (config.kind) {
    case SourceKind::FdsnWs:
        return new FdsnWsSource(config);
    case SourceKind::Wws:
        return new WwsSource(config);
    case SourceKind::SeedLink:
        return new SeedLinkSource(config);
    case SourceKind::Earthworm:
        return new EwsSource(config);
    case SourceKind::LocalFile:
        return new LocalFileSource(config);
    case SourceKind::Demo:
        return new DemoSource(config);
    }
    return nullptr;
}

bool SourceManager::reuseConnection(const SourceConfig &config)
{
    for (Entry &entry : m_entries) {
        if (!entry.thread || !entry.thread->isRunning())
            continue;
        if (entry.config.kind != config.kind)
            continue;
        if (normalizeEndpoint(entry.config.endpoint) != normalizeEndpoint(config.endpoint))
            continue;

        // 订阅命令必须在该数据源自己的线程里写 socket / 发请求
        switch (config.kind) {
        case SourceKind::SeedLink: {
            auto *source = dynamic_cast<SeedLinkSource *>(entry.source);
            if (!source)
                break;
            QMetaObject::invokeMethod(
                source, [source, config]() { source->addSubscription(config); },
                Qt::QueuedConnection);
            return true;
        }
        case SourceKind::Earthworm: {
            auto *source = dynamic_cast<EwsSource *>(entry.source);
            if (!source)
                break;
            QMetaObject::invokeMethod(
                source, [source, config]() { source->addSubscription(config); },
                Qt::QueuedConnection);
            return true;
        }
        case SourceKind::FdsnWs:
        case SourceKind::Wws: {
            // HTTP 数据源：多个台站并入同一实例，共用同一条 HTTP 长连接
            auto *source = dynamic_cast<HttpWaveSource *>(entry.source);
            if (!source)
                break;
            QMetaObject::invokeMethod(
                source, [source, config]() { source->addSubscription(config); },
                Qt::QueuedConnection);
            return true;
        }
        default:
            break;
        }
    }
    return false;
}

bool SourceManager::addSource(const SourceConfig &config)
{
    IDataSource *source = createSource(config);
    if (!source)
        return false;

    auto *thread = new QThread(this);
    thread->setObjectName(QStringLiteral("source-%1").arg(config.name));
    source->moveToThread(thread);

    Entry entry;
    entry.config = config;
    entry.source = source;
    entry.thread = thread;
    entry.status = QStringLiteral("启动中");
    m_entries.append(entry);

    const int index = m_entries.size() - 1;

    connect(thread, &QThread::started, source, [source]() { source->start(); });
    connect(thread, &QThread::finished, source, &QObject::deleteLater);

    connect(source, &IDataSource::blocksReady, this,
            [this](const QVector<SampleBlock> &blocks) { handleBlocks(blocks); },
            Qt::QueuedConnection);
    connect(source, &IDataSource::channelsReady, this,
            [this](const QVector<ChannelInfo> &channels) { handleChannels(channels); },
            Qt::QueuedConnection);
    connect(source, &IDataSource::statusChanged, this, [this, index](const QString &status) {
        if (index < m_entries.size()) {
            m_entries[index].status = status;
            emit sourceStatusChanged(index, status);
        }
    });
    connect(source, &IDataSource::errorOccurred, this, [this, index](const QString &message) {
        if (index < m_entries.size())
            emit errorRaised(QStringLiteral("[%1] %2").arg(m_entries.at(index).config.name, message));
    });

    thread->start();
    emit sourcesChanged();
    return true;
}

void SourceManager::stopSource(int index)
{
    if (index < 0 || index >= m_entries.size())
        return;
    Entry &entry = m_entries[index];
    if (!entry.thread || !entry.thread->isRunning())
        return;
    QMetaObject::invokeMethod(entry.source, [source = entry.source]() { source->stop(); },
                              Qt::BlockingQueuedConnection);
    entry.status = QStringLiteral("已停止");
    emit sourceStatusChanged(index, entry.status);
}

void SourceManager::stopAll()
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &entry = m_entries[i];
        if (!entry.thread || !entry.thread->isRunning())
            continue;
        QMetaObject::invokeMethod(entry.source, [source = entry.source]() { source->stop(); },
                                  Qt::BlockingQueuedConnection);
    }
}

void SourceManager::removeAll()
{
    for (Entry &entry : m_entries) {
        if (!entry.thread)
            continue;
        if (entry.thread->isRunning()) {
            QMetaObject::invokeMethod(entry.source, [source = entry.source]() { source->stop(); },
                                      Qt::BlockingQueuedConnection);
            entry.thread->quit();
            entry.thread->wait(3000);
        }
        // source 由 QThread::finished → deleteLater 在子线程退出时回收
        entry.thread->deleteLater();
    }
    m_entries.clear();
    emit sourcesChanged();
}

QString SourceManager::nameAt(int index) const
{
    if (index < 0 || index >= m_entries.size())
        return QString();
    return m_entries.at(index).config.name;
}

QString SourceManager::statusAt(int index) const
{
    if (index < 0 || index >= m_entries.size())
        return QString();
    return m_entries.at(index).status;
}

QString SourceManager::kindAt(int index) const
{
    if (index < 0 || index >= m_entries.size())
        return QString();
    switch (m_entries.at(index).config.kind) {
    case SourceKind::FdsnWs: return QStringLiteral("FDSNWS");
    case SourceKind::Wws: return QStringLiteral("WWS");
    case SourceKind::SeedLink: return QStringLiteral("SeedLink");
    case SourceKind::Earthworm: return QStringLiteral("EWS");
    case SourceKind::LocalFile: return QStringLiteral("本地文件");
    case SourceKind::Demo: return QStringLiteral("模拟源");
    }
    return QString();
}

void SourceManager::handleBlocks(const QVector<SampleBlock> &blocks)
{
    if (m_model)
        m_model->ingestMany(blocks);
}

void SourceManager::handleChannels(const QVector<ChannelInfo> &channels)
{
    if (!m_model)
        return;
    for (const ChannelInfo &info : channels)
        m_model->upsertChannel(info);
}

} // namespace sw
