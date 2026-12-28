#include "data/HttpWaveSource.h"

#include "core/TimeUtil.h"
#include "data/AndroidHttp.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTimer>
#include <QXmlStreamReader>

namespace sw {

HttpWaveSource::HttpWaveSource(const SourceConfig &config, QObject *parent)
    : IDataSource(parent)
    , m_config(config)
{
    m_subs.append(config);
    m_subEndMs.append(0);
    m_channelEnds.append(QHash<QString, qint64>());
    m_subStationRequested.append(false);
    m_pollSeconds = qMax(1, config.refreshSeconds);
}

const SourceConfig &HttpWaveSource::activeConfig() const
{
    if (m_activeSub >= 0 && m_activeSub < m_subs.size())
        return m_subs.at(m_activeSub);
    return m_config;
}

void HttpWaveSource::start()
{
    if (isRunning())
        return;
    setRunning(true);

    // 在工作线程内创建网络管理器，保证对象亲和性正确
    m_nam = new QNetworkAccessManager(this);
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &HttpWaveSource::poll);

    setStatus(QStringLiteral("连接 %1 ...").arg(m_config.endpoint));

    if (m_config.realtime)
        requestStations();

    poll();
}

void HttpWaveSource::stop()
{
    if (!isRunning())
        return;
    setRunning(false);
    m_activeSub = -1;
    if (m_timer) {
        m_timer->stop();
        m_timer = nullptr;
    }
    if (m_nam) {
        m_nam->deleteLater();
        m_nam = nullptr;
    }
    setStatus(QStringLiteral("已停止"));
}

void HttpWaveSource::addSubscription(const SourceConfig &config)
{
    m_subs.append(config);
    m_subEndMs.append(0);
    m_channelEnds.append(QHash<QString, qint64>());
    m_subStationRequested.append(false);
    if (!isRunning())
        return;
    if (config.realtime)
        requestStations();
    // 空闲等待下一轮时立即触发一次，让新台站尽快出图
    if (m_timer && !m_timer->isActive() && m_activeSub < 0)
        scheduleNext(1);
    setStatus(QStringLiteral("已追加订阅 %1").arg(config.name));
}

void HttpWaveSource::setPollIntervalSeconds(int seconds)
{
    m_pollSeconds = qMax(1, seconds);
}

void HttpWaveSource::poll()
{
    if (!isRunning() || !m_nam)
        return;
    m_activeSub = -1;
    issueNext();
}

void HttpWaveSource::issueNext()
{
    if (!isRunning() || !m_nam)
        return;
    // 依次轮询本连接的每个订阅，单个订阅异步完成后再轮到下一个
    while (++m_activeSub < m_subs.size()) {
        if (issueDataRequest(m_activeSub))
            return;
    }
    m_activeSub = -1;
    scheduleNext(m_pollSeconds);
}

bool HttpWaveSource::issueDataRequest(int index)
{
    const SourceConfig &cfg = m_subs.at(index);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // 续接点取“已收到数据的末尾”，而不是本机当前时间：
    // 服务端通常滞后数秒，用当前时间续接会跳过尚未发布的区间，形成断记。
    const qint64 start = m_subEndMs.at(index) > 0
        ? m_subEndMs.at(index) - 1500
        : now - qint64(cfg.durationSeconds) * 1000;
    const qint64 end = now;
    if (end <= start)
        return false;

    const QUrl url = buildDataUrl(cfg, start, end);
    diagLog(QStringLiteral("请求 sub=%1 %2").arg(index).arg(url.toString()));
    if (!url.isValid()) {
        emit errorOccurred(QStringLiteral("请求地址无效: %1").arg(url.toString()));
        return false;
    }

    if (needsSystemHttps(url)) {
        // Android：Qt 无 OpenSSL 后端，改用系统 HTTPS 栈同步取数
        QByteArray body;
        QString failure;
        if (!androidHttpGet(url, m_timeoutMs, body, failure)) {
            diagLog(QStringLiteral("请求失败 sub=%1 %2").arg(index).arg(failure));
            emit errorOccurred(QStringLiteral("网络错误: %1").arg(failure));
            setStatus(QStringLiteral("重试中（%1）").arg(failure));
            return false;
        }
        if (!body.isEmpty()) {
            const QString parseError = processPayload(body);
            if (!parseError.isEmpty()) {
                emit errorOccurred(parseError);
                setStatus(parseError);
            } else {
                setStatus(QStringLiteral("%1 · 已接收 %2 KB")
                              .arg(cfg.station.isEmpty() ? cfg.name : cfg.station)
                              .arg(body.size() / 1024));
            }
        }
        if (m_subEndMs.at(index) <= 0)
            m_subEndMs[index] = now - 5000; // 未取到数据时保留回退窗口
        return false; // 同步完成，继续下一个订阅
    }

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Vein/1.0 (Qt)"));
    request.setTransferTimeout(m_timeoutMs);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply *reply = m_nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { onDataReply(reply); });

    setStatus(QStringLiteral("请求 %1 %2 ~ %3 · 第 %4 次")
                  .arg(cfg.station.isEmpty() ? cfg.name : cfg.station,
                       TimeUtil::clock(start), TimeUtil::clock(end))
                  .arg(++m_pollCount));
    return true;
}

void HttpWaveSource::onDataReply(QNetworkReply *reply)
{
    reply->deleteLater();
    if (!isRunning()) {
        m_activeSub = -1;
        return;
    }

    const int index = m_activeSub;
    if (reply->error() != QNetworkReply::NoError) {
        emit errorOccurred(QStringLiteral("网络错误: %1").arg(reply->errorString()));
        setStatus(QStringLiteral("重试中（%1）").arg(reply->errorString()));
        m_activeSub = -1;
        scheduleNext(qMax(2, m_pollSeconds));
        return;
    }

    const QByteArray payload = reply->readAll();
    if (!payload.isEmpty()) {
        const QString error = processPayload(payload);
        if (!error.isEmpty()) {
            emit errorOccurred(error);
            setStatus(error);
        } else {
            setStatus(QStringLiteral("在线 · 已接收 %1 KB").arg(payload.size() / 1024));
        }
    }
    if (index >= 0 && index < m_subEndMs.size() && m_subEndMs.at(index) <= 0)
        m_subEndMs[index] = QDateTime::currentMSecsSinceEpoch() - 5000;
    issueNext();
}

void HttpWaveSource::diagLog(const QString &line) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    QFile file(dir + QStringLiteral("/diag.log"));
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write(QDateTime::currentDateTimeUtc().toString(QStringLiteral("HH:mm:ss.zzz")).toUtf8());
        file.write(" ");
        file.write(line.toUtf8());
        file.write("\n");
    }
}

void HttpWaveSource::updateResumePoint(const QVector<SampleBlock> &blocks)
{
    const int sub = m_activeSub;
    if (sub < 0 || sub >= m_subEndMs.size() || sub >= m_channelEnds.size())
        return;

    QHash<QString, qint64> &ends = m_channelEnds[sub];
    for (const SampleBlock &block : blocks) {
        const QString key = block.id.toString();
        const qint64 end = block.endMs();
        if (end > ends.value(key, 0))
            ends[key] = end;
    }
    if (ends.isEmpty())
        return;

    // 服务端按通道分别打包发布，最晚的块会把其它通道尚未发布的区间跳过，
    // 那些区间以后再也请求不到，形成永久空洞。续接点取所有通道数据末端的
    // 最小值，让最落后的通道决定下次请求起点，落后区间会被后续轮询回填。
    qint64 minEnd = 0;
    QStringList detail;
    for (auto it = ends.constBegin(); it != ends.constEnd(); ++it) {
        if (minEnd == 0 || it.value() < minEnd)
            minEnd = it.value();
        detail << QStringLiteral("%1@%2").arg(it.key(), TimeUtil::clock(it.value()));
    }
    if (minEnd > 0)
        m_subEndMs[sub] = minEnd;
    diagLog(QStringLiteral("续接点 sub=%1 -> %2 | %3")
                .arg(sub)
                .arg(TimeUtil::clock(m_subEndMs.at(sub)), detail.join(QStringLiteral(" "))));
}

void HttpWaveSource::scheduleNext(int seconds)
{
    if (!isRunning() || !m_timer)
        return;
    m_timer->start(qMax(1, seconds) * 1000);
}

void HttpWaveSource::requestStations()
{
    if (!isRunning() || !m_nam)
        return;

    for (int i = 0; i < m_subs.size(); ++i) {
        if (m_subStationRequested.at(i))
            continue;
        const QUrl url = buildStationUrl(m_subs.at(i));
        if (!url.isValid())
            continue;
        m_subStationRequested[i] = true;

        if (needsSystemHttps(url)) {
            QByteArray body;
            QString failure;
            const bool ok = androidHttpGet(url, m_timeoutMs, body, failure);
            diagLog(QStringLiteral("台站元数据 sub=%1 ok=%2 bytes=%3 err=%4")
                        .arg(i)
                        .arg(ok)
                        .arg(body.size())
                        .arg(failure));
            if (ok && !body.isEmpty())
                handleStationXml(body);
            continue;
        }

        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Vein/1.0 (Qt)"));
        request.setTransferTimeout(m_timeoutMs);
        QNetworkReply *reply = m_nam->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply]() { onStationReply(reply); });
    }
}

void HttpWaveSource::onStationReply(QNetworkReply *reply)
{
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError)
        return;
    handleStationXml(reply->readAll());
}

bool HttpWaveSource::needsSystemHttps(const QUrl &url) const
{
#ifdef Q_OS_ANDROID
    // Android 上 Qt 的 qopensslbackend 插件虽能加载，但运行时缺 libssl/libcrypto，
    // supportsSsl() 会误报为真且握手必然失败，因此 http(s) 统一走系统网络栈。
    const QString scheme = url.scheme().toLower();
    return scheme == QLatin1String("http") || scheme == QLatin1String("https");
#else
    Q_UNUSED(url)
    return false;
#endif
}

void HttpWaveSource::handleStationXml(const QByteArray &xml)
{
    if (xml.isEmpty())
        return;

    // FDSN StationXML 台站元数据解析
    QVector<ChannelInfo> channels;
    QXmlStreamReader reader(xml);
    ChannelInfo current;
    double lat = 0, lon = 0, elev = 0;
    QString netCode, staCode;
    qint64 chEndMs = 0;
    bool inChannel = false;
    bool inSensitivity = false;
    bool inSensor = false;

    while (!reader.atEnd()) {
        const QXmlStreamReader::TokenType token = reader.readNext();

        if (token == QXmlStreamReader::EndElement
            && reader.name() == QLatin1String("Channel")) {
            // 只保留仍在使用的时代（无 endDate 或最近一周内结束），
            // 否则台站 XML 里几十个历史时代会生成大量 0 采样点的空通道
            const qint64 recent = QDateTime::currentMSecsSinceEpoch() - 7LL * 24 * 3600 * 1000;
            if (inChannel && current.id.isValid()
                && (chEndMs == 0 || chEndMs >= recent)) {
                current.hasStationMeta = true;
                channels.append(current);
            }
            inChannel = false;
            inSensitivity = false;
            inSensor = false;
            current = ChannelInfo();
            continue;
        }
        // 灵敏度只取 InstrumentSensitivity/Value；通道块内还有多级 StageGain 的 Value
        //（常见 1.0），之前取最后一个 Value 导致灵敏度恒为 1
        if (token == QXmlStreamReader::EndElement
            && reader.name() == QLatin1String("InstrumentSensitivity")) {
            inSensitivity = false;
            continue;
        }
        // Sensor 是复合元素（含 Type/Description/Manufacturer 等子节点），
        // 对它调用 readElementText() 会抛 "Expected character data" 并让整份 XML 解析中止
        if (token == QXmlStreamReader::EndElement
            && reader.name() == QLatin1String("Sensor")) {
            inSensor = false;
            continue;
        }
        if (token != QXmlStreamReader::StartElement)
            continue;

        const QString name = reader.name().toString();
        if (name == QLatin1String("Network")) {
            netCode = reader.attributes().value(QStringLiteral("code")).toString();
        } else if (name == QLatin1String("Station")) {
            staCode = reader.attributes().value(QStringLiteral("code")).toString();
        } else if (name == QLatin1String("Latitude")) {
            lat = reader.readElementText().toDouble();
        } else if (name == QLatin1String("Longitude")) {
            lon = reader.readElementText().toDouble();
        } else if (name == QLatin1String("Elevation")) {
            elev = reader.readElementText().toDouble();
        } else if (name == QLatin1String("Channel")) {
            inChannel = true;
            // 通道块结束后 current 会被重置，网络/台站码要在此重新写入，否则后续通道 id 不合法被丢弃
            current.id.network = netCode;
            current.id.station = staCode;
            current.id.location = reader.attributes().value(QStringLiteral("locationCode")).toString();
            current.id.channel = reader.attributes().value(QStringLiteral("code")).toString();
            chEndMs = 0;
            const QString endText = reader.attributes().value(QStringLiteral("endDate")).toString();
            if (endText.size() >= 19)
                chEndMs = QDateTime::fromString(endText.left(19),
                                                QStringLiteral("yyyy-MM-ddTHH:mm:ss"))
                              .toMSecsSinceEpoch();
            current.latitude = lat;
            current.longitude = lon;
            current.elevation = elev;
        } else if (inChannel && name == QLatin1String("SampleRate")) {
            current.sampleRate = reader.readElementText().toDouble();
        } else if (inChannel && name == QLatin1String("Azimuth")) {
            current.azimuth = reader.readElementText().toDouble();
        } else if (inChannel && name == QLatin1String("Dip")) {
            current.dip = reader.readElementText().toDouble();
        } else if (inChannel && name == QLatin1String("InstrumentSensitivity")) {
            inSensitivity = true;
        } else if (inChannel && inSensitivity && name == QLatin1String("Value")) {
            current.scaleFactor = reader.readElementText().toDouble();
        } else if (inChannel && name == QLatin1String("Sensor")) {
            inSensor = true;
        } else if (inChannel && inSensor && name == QLatin1String("Type")) {
            const QString type = reader.readElementText().trimmed();
            if (!type.isEmpty() && current.sensorDescription.isEmpty())
                current.sensorDescription = type;
        }
    }

    if (!channels.isEmpty())
        emit channelsReady(channels);
    if (channels.isEmpty())
        diagLog(QStringLiteral("台站元数据解析失败 err=%1 head=%2")
                    .arg(reader.errorString(),
                         QString::fromUtf8(xml.left(160)).simplified()));
    diagLog(QStringLiteral("台站元数据解析 channels=%1").arg(channels.size()));
}

void HttpWaveSource::publishBlocks(const QVector<SampleBlock> &blocks)
{
    if (blocks.isEmpty())
        return;

    // 位置码语义：留空 = 只接受空位置码，"*" = 不限，其它 = 精确匹配。
    // 部分服务端（如 FDSN 的 loc=）会把空值当通配，因此客户端再过滤一次。
    const QString location = activeConfig().location.trimmed();
    QVector<SampleBlock> kept;
    kept.reserve(blocks.size());
    for (const SampleBlock &block : blocks) {
        if (location.isEmpty() && !block.id.location.isEmpty())
            continue;
        if (!location.isEmpty() && location != QLatin1String("*")
            && block.id.location != location) {
            continue;
        }
        kept.append(block);
    }

    if (!kept.isEmpty()) {
        updateResumePoint(kept);
        emit blocksReady(kept);
    }
}

void HttpWaveSource::publishChannelInfo(const QVector<SampleBlock> &blocks)
{
    QVector<ChannelInfo> infos;
    infos.reserve(blocks.size());
    for (const SampleBlock &block : blocks) {
        const QString key = block.id.toString();
        if (m_publishedIds.contains(key))
            continue;
        m_publishedIds.insert(key);

        ChannelInfo info;
        info.id = block.id;
        info.sampleRate = block.sampleRate;
        info.startMs = block.startMs;
        info.endMs = block.endMs();
        info.streaming = true;
        infos.append(info);
    }
    if (!infos.isEmpty())
        emit channelsReady(infos);
}

} // namespace sw
