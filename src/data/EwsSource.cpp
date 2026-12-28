#include "data/EwsSource.h"

#include "core/TimeUtil.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QTimer>
#include <QtEndian>

namespace sw {

namespace {

qint64 parseEwTime(const QString &raw)
{
    QString text = raw.trimmed();
    text.remove(QLatin1Char('"'));
    if (text.isEmpty())
        return 0;

    static const QStringList formats = {
        QStringLiteral("yyyyMMddHHmmss"), QStringLiteral("yyyyMMddHHmm"),
        QStringLiteral("yyyy/MM/dd HH:mm:ss.zzz"), QStringLiteral("yyyy/MM/dd HH:mm:ss"),
        QStringLiteral("yyyy-MM-dd HH:mm:ss"), QStringLiteral("yyyy-MM-ddTHH:mm:ss")
    };
    for (const QString &format : formats) {
        const QDateTime dt = QDateTime::fromString(text, format);
        if (dt.isValid()) {
            QDateTime utc = dt;
            utc.setTimeSpec(Qt::UTC);
            return utc.toMSecsSinceEpoch();
        }
    }
    return TimeUtil::parseIso(text);
}

bool looksLikeTime(const QString &token)
{
    if (token.size() < 8)
        return false;
    static const QRegularExpression pattern(QStringLiteral("^\\d{8,14}(\\.\\d+)?$|^\\d{4}[/-]\\d{2}"));
    return pattern.match(token).hasMatch();
}

QString readCString(const QByteArray &data, int offset, int length)
{
    const QByteArray raw = data.mid(offset, length);
    int end = raw.indexOf('\0');
    if (end < 0)
        end = raw.size();
    return QString::fromLatin1(raw.left(end)).trimmed();
}

/// 台网/台站/通道过滤：支持 * 与 ? 通配、逗号分隔多值；空或 "*" 表示不限
bool matchesPattern(const QString &pattern, const QString &value)
{
    if (pattern.isEmpty() || pattern == QLatin1String("*"))
        return true;
    const QStringList parts = pattern.split(QLatin1Char(','));
    for (QString part : parts) {
        part = part.trimmed();
        if (part.isEmpty())
            continue;
        if (part.contains(QLatin1Char('?')) || part.contains(QLatin1Char('*'))) {
            const QString regex = QRegularExpression::wildcardToRegularExpression(part);
            if (QRegularExpression(regex, QRegularExpression::CaseInsensitiveOption)
                    .match(value)
                    .hasMatch()) {
                return true;
            }
        } else if (part.compare(value, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

EwsSource::EwsSource(const SourceConfig &config, QObject *parent)
    : IDataSource(parent)
    , m_config(config)
{
    m_subs.append(config);
    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    m_reconnectTimer->setInterval(5000);
    connect(m_reconnectTimer, &QTimer::timeout, this, &EwsSource::connectToServer);
}

void EwsSource::parseEndpoint(const QString &endpoint, QString &host, quint16 &port)
{
    QString text = endpoint.trimmed();
    text.remove(QRegularExpression(QStringLiteral("^[a-zA-Z]+://")));
    while (text.endsWith(QLatin1Char('/')))
        text.chop(1);
    port = 16022;
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon > 0) {
        bool ok = false;
        const int candidate = text.mid(colon + 1).toInt(&ok);
        if (ok && candidate > 0 && candidate < 65536) {
            port = quint16(candidate);
            text = text.left(colon);
        }
    }
    host = text;
}

void EwsSource::start()
{
    if (isRunning())
        return;
    setRunning(true);

    if (!m_socket) {
        m_socket = new QTcpSocket(this);
        connect(m_socket, &QTcpSocket::connected, this, &EwsSource::onConnected);
        connect(m_socket, &QTcpSocket::readyRead, this, &EwsSource::onReadyRead);
        connect(m_socket, &QTcpSocket::disconnected, this, &EwsSource::onDisconnected);
        connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            emit errorOccurred(QStringLiteral("EWS 连接错误: %1").arg(m_socket->errorString()));
        });
    }

    if (!m_menuTimer) {
        m_menuTimer = new QTimer(this);
        m_menuTimer->setSingleShot(true);
        m_menuTimer->setInterval(2500);
        connect(m_menuTimer, &QTimer::timeout, this, [this]() {
            if (m_menuDone)
                return;
            m_menuAll = parseMenu(m_buffer);
            m_buffer.clear();
            rebuildMenu();

            if (m_menu.isEmpty()) {
                emit errorOccurred(QStringLiteral("EWS 通道目录为空或无法解析"));
                setStatus(QStringLiteral("目录解析失败"));
                return;
            }
            m_menuDone = true;
            setStatus(QStringLiteral("目录 %1 个通道").arg(m_menu.size()));
            requestData();
            if (m_pollTimer)
                m_pollTimer->start();
        });
    }
    if (!m_pollTimer) {
        m_pollTimer = new QTimer(this);
        m_pollTimer->setInterval(qMax(1, m_config.refreshSeconds) * 1000);
        connect(m_pollTimer, &QTimer::timeout, this, &EwsSource::requestData);
    }

    connectToServer();
}

void EwsSource::rebuildMenu()
{
    m_menu.clear();
    for (const MenuEntry &entry : m_menuAll) {
        for (const SourceConfig &sub : m_subs) {
            if (!matchesPattern(sub.station, entry.id.station))
                continue;
            if (!matchesPattern(sub.channel, entry.id.channel))
                continue;
            if (!matchesPattern(sub.network, entry.id.network))
                continue;
            // 位置码：留空 = 只要空位置码，"*" = 不限，其它精确匹配
            const QString location = sub.location.trimmed();
            if (location != QLatin1String("*") && entry.id.location != location)
                continue;
            m_menu.append(entry);
            break;
        }
        if (m_menu.size() >= 150)
            break;
    }
}

void EwsSource::addSubscription(const SourceConfig &config)
{
    m_subs.append(config);
    if (!isRunning())
        return;
    if (!m_menuAll.isEmpty()) {
        rebuildMenu();
        requestData();
    }
    setStatus(QStringLiteral("已追加订阅 %1").arg(config.station));
}

void EwsSource::stop()
{
    if (!isRunning())
        return;
    setRunning(false);
    if (m_menuTimer)
        m_menuTimer->stop();
    if (m_pollTimer)
        m_pollTimer->stop();
    if (m_reconnectTimer)
        m_reconnectTimer->stop();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    setStatus(QStringLiteral("已停止"));
}

void EwsSource::connectToServer()
{
    if (!isRunning() || !m_socket)
        return;
    QString host;
    quint16 port = 16022;
    parseEndpoint(m_config.endpoint, host, port);
    if (host.isEmpty()) {
        emit errorOccurred(QStringLiteral("EWS 地址为空"));
        return;
    }
    m_buffer.clear();
    m_menuDone = false;
    m_menu.clear();
    setStatus(QStringLiteral("连接 %1:%2 ...").arg(host).arg(port));
    m_socket->abort();
    m_socket->connectToHost(host, port);
}

void EwsSource::onConnected()
{
    setStatus(QStringLiteral("已连接，请求通道目录"));
    requestMenu();
    if (m_menuTimer)
        m_menuTimer->start();
}

void EwsSource::requestMenu()
{
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
        m_socket->write("GetMenu\r\n");
}

QString EwsSource::formatRequestTime(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, Qt::UTC)
        .toString(QStringLiteral("yyyyMMddHHmmss"));
}

void EwsSource::requestData()
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
        return;
    if (m_menu.isEmpty())
        return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 start = m_lastEndMs > 0 ? m_lastEndMs - 1000
                                         : now - qint64(m_config.durationSeconds) * 1000;

    for (const MenuEntry &entry : m_menu) {
        const QString cmd = QStringLiteral("GetData %1 %2 %3\r\n")
                                .arg(entry.pin)
                                .arg(formatRequestTime(start), formatRequestTime(now));
        m_socket->write(cmd.toUtf8());
    }
    m_lastEndMs = now;
    setStatus(QStringLiteral("轮询 %1 通道 · %2").arg(m_menu.size()).arg(TimeUtil::clock(now)));
}

void EwsSource::onReadyRead()
{
    if (!m_socket)
        return;
    m_buffer.append(m_socket->readAll());
    if (!m_menuDone)
        return;   // 目录阶段由定时器统一解析

    int consumed = 0;
    const QVector<DataPacket> packets = parseDataFrames(m_buffer, &consumed);
    if (consumed > 0)
        m_buffer.remove(0, consumed);

    if (packets.isEmpty())
        return;

    QVector<SampleBlock> blocks;
    QVector<ChannelInfo> infos;
    blocks.reserve(packets.size());
    for (const DataPacket &packet : packets) {
        if (packet.samples.isEmpty())
            continue;
        SampleBlock block;
        block.id = packet.id;
        block.startMs = packet.startMs;
        block.sampleRate = 0.0;
        for (const MenuEntry &entry : m_menu) {
            if (entry.id == packet.id) {
                block.sampleRate = entry.rate;
                break;
            }
        }
        if (block.sampleRate <= 0.0)
            continue;
        block.samples = packet.samples;
        blocks.append(block);

        ChannelInfo info;
        info.id = packet.id;
        info.sampleRate = block.sampleRate;
        info.startMs = block.startMs;
        info.endMs = block.endMs();
        info.streaming = true;
        infos.append(info);
    }

    if (!blocks.isEmpty()) {
        emit blocksReady(blocks);
        emit channelsReady(infos);
        setStatus(QStringLiteral("已接收 %1 帧").arg(blocks.size()));
    }
}

void EwsSource::onDisconnected()
{
    if (!isRunning())
        return;
    setStatus(QStringLiteral("连接断开，5 秒后重连"));
    emit errorOccurred(QStringLiteral("EWS 连接断开"));
    if (m_reconnectTimer)
        m_reconnectTimer->start();
}

QVector<EwsSource::MenuEntry> EwsSource::parseMenu(const QByteArray &text)
{
    QVector<MenuEntry> entries;
    const QStringList lines = QString::fromLatin1(text).split(QLatin1Char('\n'));

    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        QStringList tokens = line.split(QRegularExpression(QStringLiteral("\\s+")),
                                        Qt::SkipEmptyParts);
        if (tokens.size() < 6)
            continue;

        // 统一去掉可能的命令回显前缀
        if (tokens.first().compare(QLatin1String("RSP:"), Qt::CaseInsensitive) == 0)
            tokens.removeFirst();
        if (tokens.size() < 6)
            continue;

        MenuEntry entry;
        // 标准顺序：<sta> <cha> <net> <loc> <start> <end> <rate> <pin>
        if (!looksLikeTime(tokens.at(4))) {
            // 兼容 <net> <sta> <loc> <cha> 顺序且时间为后续字段的变体
            int timeIndex = -1;
            for (int i = 4; i < tokens.size(); ++i) {
                if (looksLikeTime(tokens.at(i))) {
                    timeIndex = i;
                    break;
                }
            }
            if (timeIndex < 0)
                continue;
            if (timeIndex >= 6) {
                entry.startMs = parseEwTime(tokens.at(timeIndex));
                entry.endMs = parseEwTime(tokens.at(timeIndex + 1));
                entry.rate = tokens.value(timeIndex + 2).toDouble();
                entry.pin = tokens.value(timeIndex + 3).toInt();
                entry.id.station = tokens.at(0);
                entry.id.channel = tokens.at(1);
                entry.id.network = tokens.at(2);
                entry.id.location = tokens.at(3) == QLatin1String("--") ? QString()
                                                                         : tokens.at(3);
            } else {
                continue;
            }
        } else {
            entry.id.station = tokens.at(0);
            entry.id.channel = tokens.at(1);
            entry.id.network = tokens.at(2);
            entry.id.location = tokens.at(3) == QLatin1String("--") ? QString() : tokens.at(3);
            entry.startMs = parseEwTime(tokens.at(4));
            entry.endMs = parseEwTime(tokens.at(5));
            entry.rate = tokens.value(6).toDouble();
            entry.pin = tokens.value(7).toInt();
        }

        if (!entry.id.isValid() || entry.rate <= 0.0)
            continue;
        if (!entry.id.isValid() || entry.rate <= 0.0)
            continue;
        entries.append(entry);
        if (entries.size() >= 250)
            break;
    }
    return entries;
}

QVector<EwsSource::DataPacket> EwsSource::parseDataFrames(const QByteArray &raw, int *consumed)
{
    QVector<DataPacket> packets;
    int offset = 0;

    // 先判断某头长下的包头结构是否合理（不看数据长度）
    auto headerValid = [&raw, &offset](int headerSize) {
        if (raw.size() - offset < headerSize)
            return false;
        const int bytes = qFromBigEndian<qint32>(
            reinterpret_cast<const uchar *>(raw.constData() + offset + 4));
        if (bytes < 0 || bytes % 4 != 0)
            return false;
        const QString station = readCString(raw, offset + 24, 8);
        const QString channel = readCString(raw, offset + 32, 4);
        return !station.isEmpty() && !channel.isEmpty();
    };

    while (raw.size() - offset >= 48) {
        const int headerSize = headerValid(64) ? 64 : (headerValid(48) ? 48 : 0);
        if (headerSize == 0)
            break;   // 失步，等待更多数据

        const int bytes = qFromBigEndian<qint32>(
            reinterpret_cast<const uchar *>(raw.constData() + offset + 4));
        if (raw.size() - offset - headerSize < bytes)
            break;   // 半包

        if (bytes == 0) {
            offset += headerSize;
            continue;   // 结束标记包
        }

        DataPacket packet;
        const quint32 startHi = qFromBigEndian<quint32>(
            reinterpret_cast<const uchar *>(raw.constData() + offset + 8));
        const quint32 startLo = qFromBigEndian<quint32>(
            reinterpret_cast<const uchar *>(raw.constData() + offset + 12));
        packet.startMs = (qint64(startHi) * 4294967296LL + qint64(startLo)) * 1000;
        packet.id.station = readCString(raw, offset + 24, 8);
        packet.id.channel = readCString(raw, offset + 32, 4);
        packet.id.network = readCString(raw, offset + 36, 4);
        packet.id.location = readCString(raw, offset + 40, 3);

        const int count = bytes / 4;
        packet.samples.resize(count);
        for (int i = 0; i < count; ++i) {
            const qint32 value = qFromBigEndian<qint32>(
                reinterpret_cast<const uchar *>(raw.constData() + offset + headerSize + i * 4));
            packet.samples[i] = float(value);
        }

        offset += headerSize + bytes;
        packets.append(packet);
    }

    if (consumed)
        *consumed = offset;
    return packets;
}

} // namespace sw
