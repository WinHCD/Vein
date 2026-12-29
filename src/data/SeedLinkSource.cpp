#include "data/SeedLinkSource.h"

#include "core/TimeUtil.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

#ifdef Q_OS_ANDROID
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#endif

namespace sw {

namespace {
constexpr int kPacketHeaderSize = 8;

QByteArray buildPacket(char type, const QByteArray &payload)
{
    QByteArray packet;
    packet.reserve(kPacketHeaderSize + payload.size());
    packet.append('S');
    packet.append('L');
    packet.append(char(0));
    packet.append(char(0));
    packet.append(char((payload.size() >> 8) & 0xFF));
    packet.append(char(payload.size() & 0xFF));
    packet.append(type);
    packet.append(char(0));
    packet.append(payload);
    return packet;
}
} // namespace

SeedLinkSource::SeedLinkSource(const SourceConfig &config, QObject *parent)
    : IDataSource(parent)
    , m_config(config)
{
    m_subscriptions.append({config.network, config.station, config.channel, config.location});

    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    m_reconnectTimer->setInterval(5000);
    connect(m_reconnectTimer, &QTimer::timeout, this, &SeedLinkSource::connectToServer);

    m_watchdog = new QTimer(this);
    m_watchdog->setInterval(10000);
    connect(m_watchdog, &QTimer::timeout, this, &SeedLinkSource::checkDataStall);

    // 回前台宽限：疑似半开连接先等一小段时间看是否真有包，无包再强制重连
    m_resumeGrace = new QTimer(this);
    m_resumeGrace->setSingleShot(true);
    m_resumeGrace->setInterval(6000);
    connect(m_resumeGrace, &QTimer::timeout, this, &SeedLinkSource::onResumeGraceTimeout);

    // 连接超时：断网恢复期系统默认要 30 秒以上才判失败，显式 10 秒重试更快恢复
    m_connectTimeout = new QTimer(this);
    m_connectTimeout->setSingleShot(true);
    m_connectTimeout->setInterval(10000);
    connect(m_connectTimeout, &QTimer::timeout, this, &SeedLinkSource::onConnectTimeout);

    // 心跳：applicationStateChanged 在部分机型/唤醒路径下会缺失，
    // 用真实时钟跨度兜底检测“事件循环被冻结”，恢复后同样走连接自愈
    m_heartbeat = new QTimer(this);
    m_heartbeat->setInterval(2000);
    connect(m_heartbeat, &QTimer::timeout, this, &SeedLinkSource::checkFreezeJump);

    // 数据合并：通配订阅（如台站填 *）时服务端一次会推几十上百路包，
    // 逐包 emit 会给 UI 线程排队上千个事件，表现为窗口不走了、点哪儿都没反应；
    // 这里统一按 100 ms 合并成一批再发
    m_flush = new QTimer(this);
    m_flush->setSingleShot(true);
    m_flush->setInterval(100);
    connect(m_flush, &QTimer::timeout, this, &SeedLinkSource::flushPending);

    // 锁屏/后台被系统冻结后，回前台时主动评估连接（被动断线事件可能已丢失或延迟）
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                if (state == Qt::ApplicationActive)
                    resumeFromBackground();
            });
}

bool SeedLinkSource::wildMatch(const QString &pattern, const QString &value)
{
    const QString trimmed = pattern.trimmed();
    if (trimmed.isEmpty() || trimmed == QLatin1String("*"))
        return true;

    const QStringList parts = trimmed.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString p = part.trimmed();
        if (p.isEmpty())
            continue;
        int pi = 0;
        int vi = 0;
        int star = -1;
        int mark = 0;
        while (vi < value.size()) {
            if (pi < p.size()
                && (p.at(pi) == QLatin1Char('?') || p.at(pi) == value.at(vi))) {
                ++pi;
                ++vi;
            } else if (pi < p.size() && p.at(pi) == QLatin1Char('*')) {
                star = pi++;
                mark = vi;
            } else if (star >= 0) {
                pi = star + 1;
                vi = ++mark;
            } else {
                break;
            }
        }
        while (pi < p.size() && p.at(pi) == QLatin1Char('*'))
            ++pi;
        if (pi == p.size() && vi == value.size())
            return true;
    }
    return false;
}

bool SeedLinkSource::acceptsStream(const TraceId &id) const
{
    for (const Subscription &sub : m_subscriptions) {
        if (!wildMatch(sub.network, id.network) || !wildMatch(sub.station, id.station)
            || !wildMatch(sub.channel, id.channel)) {
            continue;
        }
        const QString loc = sub.location.trimmed();
        if (loc == QLatin1String("*") || id.location == loc)
            return true;
    }
    return false;
}

void SeedLinkSource::parseEndpoint(const QString &endpoint, QString &host, quint16 &port)
{
    QString text = endpoint.trimmed();
    text.remove(QRegularExpression(QStringLiteral("^[a-zA-Z]+://")));
    while (text.endsWith(QLatin1Char('/')))
        text.chop(1);
    port = 18000;
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon > 0 && !text.contains(QLatin1Char(']'))) {
        bool ok = false;
        const int candidate = text.mid(colon + 1).toInt(&ok);
        if (ok && candidate > 0 && candidate < 65536) {
            port = quint16(candidate);
            text = text.left(colon);
        }
    }
    host = text;
}

void SeedLinkSource::start()
{
    if (isRunning())
        return;
    setRunning(true);
    if (m_watchdog)
        m_watchdog->start();
    if (m_heartbeat) {
        m_lastTickMs = QDateTime::currentMSecsSinceEpoch();
        m_heartbeat->start();
    }

    if (!m_socket) {
        m_socket = new QTcpSocket(this);
        connect(m_socket, &QTcpSocket::connected, this, &SeedLinkSource::onConnected);
        connect(m_socket, &QTcpSocket::readyRead, this, &SeedLinkSource::onReadyRead);
        connect(m_socket, &QTcpSocket::disconnected, this, &SeedLinkSource::onDisconnected);
        connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            emit errorOccurred(QStringLiteral("SeedLink 连接错误: %1").arg(m_socket->errorString()));
            // 半开连接被 keepalive 判死、或系统回收 socket 时，error 后不一定再发
            // disconnected，这里兜底调度重连（已有连接尝试时不重复）
            if (isRunning() && m_socket
                && m_socket->state() == QAbstractSocket::UnconnectedState
                && m_reconnectTimer && !m_reconnectTimer->isActive()) {
                setStatus(QStringLiteral("连接异常，5 秒后重连"));
                m_reconnectTimer->start();
            }
        });
    }
    connectToServer();
}

void SeedLinkSource::stop()
{
    if (!isRunning())
        return;
    setRunning(false);
    if (m_watchdog)
        m_watchdog->stop();
    if (m_heartbeat)
        m_heartbeat->stop();
    if (m_resumeGrace)
        m_resumeGrace->stop();
    if (m_reconnectTimer)
        m_reconnectTimer->stop();
    if (m_flush) {
        m_flush->stop();
        m_pendingBlocks.clear();
        m_pendingInfos.clear();
    }
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    setStatus(QStringLiteral("已停止"));
}

void SeedLinkSource::connectToServer()
{
    if (!isRunning() || !m_socket)
        return;
    // 任何主动重连都先取消待定的重连定时器，
    // 否则定时器会在健康连接上再次 abort，形成"每 5 秒断一次"的循环
    if (m_reconnectTimer)
        m_reconnectTimer->stop();
    if (m_resumeGrace)
        m_resumeGrace->stop();

    QString host;
    quint16 port = 18000;
    parseEndpoint(m_config.endpoint, host, port);
    if (host.isEmpty()) {
        emit errorOccurred(QStringLiteral("SeedLink 地址为空"));
        return;
    }

    m_buffer.clear();
    m_stream.reset();
    m_helloDone = false;
    m_started = false;

    setStatus(QStringLiteral("连接 %1:%2 ...").arg(host).arg(port));
    m_connectAttemptMs = QDateTime::currentMSecsSinceEpoch();
    m_socket->abort();
    m_socket->connectToHost(host, port);
    if (m_connectTimeout)
        m_connectTimeout->start();
}

void SeedLinkSource::onConnected()
{
    m_manualReconnect = false;
    m_connectedAtMs = QDateTime::currentMSecsSinceEpoch();
    m_lastPacketMs = 0;
    if (m_resumeGrace)
        m_resumeGrace->stop();
    if (m_connectTimeout)
        m_connectTimeout->stop();
    m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
#ifdef Q_OS_ANDROID
    // 半开连接约 20 + 5*3 = 35 秒内被内核发现，触发 disconnected/error 后自动重连；
    // 台站掉线时 keepalive 应答正常，不会误判
    const int fd = m_socket->socketDescriptor();
    if (fd >= 0) {
        int idle = 20, interval = 5, count = 3;
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
    }
#endif
    setStatus(QStringLiteral("已连接，发送 HELLO"));
    sendLine("HELLO\r\n");
}

void SeedLinkSource::sendLine(const QByteArray &line)
{
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->write(line);
        m_socket->flush();
    }
}

void SeedLinkSource::onReadyRead()
{
    if (!m_socket)
        return;
    m_buffer.append(m_socket->readAll());
    processBuffer();
}

void SeedLinkSource::onDisconnected()
{
    if (m_connectTimeout)
        m_connectTimeout->stop();
    if (!isRunning())
        return;
    diagLog(QStringLiteral("连接断开 manual=%1").arg(m_manualReconnect));
    if (m_manualReconnect) {
        // 追加订阅触发的主动重新协商，不是故障，不报错也不再挂重连定时器
        m_manualReconnect = false;
        return;
    }
    // 已有新的连接尝试在进行时，不再叠加定时器
    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState)
        return;
    setStatus(QStringLiteral("连接断开，5 秒后重连"));
    emit errorOccurred(QStringLiteral("SeedLink 连接断开"));
    if (m_reconnectTimer)
        m_reconnectTimer->start();
}

QVector<SeedLinkSource::Packet> SeedLinkSource::splitPackets(QByteArray &buffer)
{
    QVector<Packet> packets;
    while (!buffer.isEmpty()) {
        const bool binary = buffer.size() >= 2 && quint8(buffer.at(0)) == 'S'
            && quint8(buffer.at(1)) == 'L';

        if (!binary) {
            // 非结构化文本（握手横幅、OK/ERROR/END 等），按行切分
            const int newline = buffer.indexOf("\r\n");
            if (newline < 0)
                break;
            Packet packet;
            packet.type = 'I';
            packet.payload = buffer.left(newline);
            buffer.remove(0, newline + 2);
            packets.append(packet);
            continue;
        }

        if (buffer.size() < kPacketHeaderSize)
            break; // 包头未收全

        // SeedLink v3 包头：'S','L' + 6 位 ASCII 序号，共 8 字节，
        // 之后直接跟载荷（数据包为 miniSEED 记录，长度取自 blockette 1000）。
        const int recordLength = miniSeedRecordLength(buffer.mid(kPacketHeaderSize));
        if (recordLength > 0) {
            if (buffer.size() < kPacketHeaderSize + recordLength)
                break; // 半包，等待后续数据
            Packet packet;
            packet.type = 'D';
            packet.sequence = buffer.mid(2, 6);
            packet.payload = buffer.mid(kPacketHeaderSize, recordLength);
            buffer.remove(0, kPacketHeaderSize + recordLength);
            packets.append(packet);
            continue;
        }

        // 载荷不是 miniSEED 时（INFO 等），按文本行处理
        const int newline = buffer.indexOf("\r\n", kPacketHeaderSize);
        if (newline < 0)
            break;
        Packet packet;
        packet.type = 'I';
        packet.payload = buffer.mid(kPacketHeaderSize, newline - kPacketHeaderSize);
        buffer.remove(0, newline + 2);
        packets.append(packet);
    }
    return packets;
}

int SeedLinkSource::miniSeedRecordLength(const QByteArray &data)
{
    // 需要完整固定头（48 字节）才能读到 blockette 指针
    if (data.size() < 48)
        return 0;
    for (int i = 0; i < 6; ++i) {
        if (!isdigit(static_cast<unsigned char>(data.at(i))))
            return 0; // miniSEED 记录以 6 位数字序号开头
    }
    const int firstBlockette = (quint8(data.at(46)) << 8) | quint8(data.at(47));
    if (data.size() < 56)
        return 0;
    // 遍历 blockette 链，查找 1000（记录长度按 2 的幂编码）
    int blockette = firstBlockette;
    while (blockette > 0 && blockette + 4 <= data.size()) {
        const int type = (quint8(data.at(blockette)) << 8) | quint8(data.at(blockette + 1));
        const int next = (quint8(data.at(blockette + 2)) << 8) | quint8(data.at(blockette + 3));
        if (type == 1000) {
            if (blockette + 7 > data.size())
                return 0;
            const int exponent = quint8(data.at(blockette + 6));
            const int length = 1 << exponent;
            return (length >= 64 && length <= 65536) ? length : 0;
        }
        blockette = next;
    }
    return 0;
}

void SeedLinkSource::checkDataStall()
{
    if (!isRunning() || !m_helloDone || !m_started)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 ref = m_lastPacketMs > 0 ? m_lastPacketMs : m_connectedAtMs;
    if (ref <= 0)
        return;
    const qint64 idle = now - ref;
    if (idle < 15000)
        return;
    // 只提示不自动重连：台站掉线时 TCP 仍健康，重连无意义；
    // 半开连接由 keepalive 发现后走 disconnected/error 的重连 + 序号续传
    const QString text = QStringLiteral("数据停滞 · 最后包 %1（%2 秒前，台站无数据或连接异常）")
                             .arg(TimeUtil::clock(ref))
                             .arg(idle / 1000);
    diagLog(text);
    setStatus(text);
}

void SeedLinkSource::onConnectTimeout()
{
    if (!isRunning() || !m_socket)
        return;
    if (m_socket->state() == QAbstractSocket::ConnectedState)
        return;
    diagLog(QStringLiteral("连接超时 10 秒，重新尝试"));
    setStatus(QStringLiteral("连接超时，3 秒后重试"));
    m_manualReconnect = true; // 超时主动断开不走故障上报
    m_socket->abort();
    m_manualReconnect = false;
    if (m_reconnectTimer)
        m_reconnectTimer->start(3000);
}

void SeedLinkSource::resumeFromBackground()
{
    if (!isRunning() || !m_socket)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 ref = m_lastPacketMs > 0 ? m_lastPacketMs : m_connectedAtMs;
    const QAbstractSocket::SocketState state = m_socket->state();
    const bool connected = state == QAbstractSocket::ConnectedState;
    const qint64 idleSec = ref > 0 ? (now - ref) / 1000 : -1;
    diagLog(QStringLiteral("回前台: connected=%1 state=%2 idle=%3s")
                .arg(connected)
                .arg(int(state))
                .arg(idleSec));

    // 正在重连中（含握手阶段）就不要重复发起，避免把刚建立的连接又打断
    if (state == QAbstractSocket::ConnectingState || state == QAbstractSocket::HostLookupState
        || (m_connectAttemptMs > 0 && now - m_connectAttemptMs < 3000)) {
        return;
    }

    if (!connected || idleSec > 30) {
        m_resumeGrace->stop();
        // 仅在真正 Connected 时置主动重连标志：abort() 才会同步发出 disconnected
        // 把标志消费掉；否则标志残留会让后续真实断线被当成“主动重连”而不再调度重连
        m_manualReconnect = connected;
        setStatus(QStringLiteral("回前台检查，恢复连接"));
        connectToServer();
        return;
    }

    // 连接“看起来”还活着，但冻结期间 socket 可能已被系统回收而本地状态未更新。
    // 给 6 秒宽限：期间有新包说明健康；仍然无包则强制重连并序号续传。
    // 心跳冻结路径与状态信号路径共用该判断——只靠状态信号会漏（部分唤醒路径不发），
    // 而误伤代价仅是一次有序号续传的静默重连。
    m_resumeMarkMs = now;
    if (m_resumeGrace)
        m_resumeGrace->start();
}

void SeedLinkSource::onResumeGraceTimeout()
{
    if (!isRunning() || !m_socket)
        return;
    const QAbstractSocket::SocketState state = m_socket->state();
    if (state != QAbstractSocket::ConnectedState) {
        m_manualReconnect = false;
        setStatus(QStringLiteral("回前台检查，恢复连接"));
        connectToServer();
        return;
    }
    const qint64 last = qMax(m_lastPacketMs, m_connectedAtMs);
    if (last > m_resumeMarkMs) {
        diagLog(QStringLiteral("回前台宽限内已收到数据，连接健康"));
        return;
    }
    diagLog(QStringLiteral("回前台宽限 6 秒无数据，强制重连并续传"));
    m_manualReconnect = true;
    setStatus(QStringLiteral("连接无数据，重连恢复"));
    connectToServer();
}

void SeedLinkSource::checkFreezeJump()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 gap = m_lastTickMs > 0 ? now - m_lastTickMs : 0;
    m_lastTickMs = now;
    if (!isRunning() || gap <= 8000)
        return; // 正常节拍（2 秒一跳），不是冻结恢复

    // 事件循环被冻结过：若期间有数据到达说明连接仍在工作，否则按回前台流程自愈
    const qint64 last = qMax(m_lastPacketMs, m_connectedAtMs);
    if (last > 0 && now - last < 5000)
        return;
    diagLog(QStringLiteral("检测到事件循环停顿 %1 ms，触发连接自愈").arg(gap));
    resumeFromBackground();
}

void SeedLinkSource::diagLog(const QString &line) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    QFile file(dir + QStringLiteral("/seedlink.log"));
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toUtf8());
        file.write(" [SeedLink] ");
        file.write(line.toUtf8());
        file.write("\n");
    }
}

void SeedLinkSource::processBuffer()
{
    const QVector<Packet> packets = splitPackets(m_buffer);
    for (const Packet &packet : packets) {
        switch (packet.type) {
        case 'D':
            handleData(packet.payload, packet.sequence);
            break;
        case 'I':
            handleInfo(packet.payload);
            break;
        case 'E':
            emit errorOccurred(QStringLiteral("SeedLink 服务端错误: %1")
                                   .arg(QString::fromLatin1(packet.payload).simplified()));
            break;
        case 'K':
        default:
            break;
        }
    }
}

void SeedLinkSource::handleInfo(const QByteArray &text)
{
    const QString info = QString::fromLatin1(text).trimmed();
    if (info.isEmpty())
        return;

    if (!m_helloDone) {
        if (info.contains(QLatin1String("ERROR"))) {
            emit errorOccurred(QStringLiteral("SeedLink 握手失败: %1").arg(info.left(200)));
            setStatus(QStringLiteral("握手失败"));
            return;
        }
        // 服务端应答可能是纯 "HELLO"，也可能是版本横幅
        // （如 "SeedLink v4.0 (...) :: SLPROTO:4.0 SLPROTO:3.1"），两者都视为握手完成
        m_helloDone = true;
        setStatus(QStringLiteral("握手完成，订阅通道"));
        sendSelection();
        // 订阅命令已发出即视为已订阅（RingServer 回 OK 而非 END，不能依赖 END 置位，
        // 否则看门狗的停滞检测永远不生效）
        m_started = true;
        diagLog(QStringLiteral("握手完成，发送 %1 路订阅").arg(m_subscriptions.size()));
        return;
    }
    if (info.contains(QLatin1String("ERROR"))) {
        if (info.contains(QLatin1String("sequence"), Qt::CaseInsensitive))
            m_seqResumeSupported = false; // 服务端不支持序号续传，降级为纯实时
        // 订阅被服务端拒绝（如位置码不存在、通配无法解析）时给出可见反馈。
        // 关键：必须立刻断开——有的服务端拒绝后仍会继续推「与订阅无关」的全网数据流，
        // 应用会一直收、一直过滤，看起来就是加载一会儿后假死
        emit errorOccurred(QStringLiteral("SeedLink 订阅被拒绝: %1").arg(info.left(160)));
        stop();
        setStatus(QStringLiteral("订阅被拒绝，已断开：%1").arg(info.simplified().left(60)));
        return;
    }
    if (!m_started && info.contains(QLatin1String("END"))) {
        m_started = true;
        const QString location = m_config.location.trimmed();
        setStatus(location.isEmpty()
                      ? QStringLiteral("已订阅，位置码留空（只接收无位置码的流）")
                      : QStringLiteral("已订阅，等待数据流"));
    }
}

QByteArray SeedLinkSource::buildSelection(const SourceConfig &config) const
{
    const QString network = config.network.isEmpty() ? QStringLiteral("*") : config.network;
    const QString station = config.station.isEmpty() ? QStringLiteral("*") : config.station;
    const QString location = config.location.trimmed();
    const QString channel = config.channel.isEmpty() ? QStringLiteral("*") : config.channel;

    // STATION/SELECT 是标准写法，台站位支持 * 和逗号列表（STATION * TW），
    // 之前对通配订阅改用 "DATA TW_*/*/BHZ" 这种带斜杠的选择器是 RingServer 不认的语法，
    // 服务端直接回 ERROR（还会继续推与订阅无关的数据）；这里统一走 STATION/SELECT
    QByteArray commands;
    {
        const QStringList stations = station.split(QLatin1Char(','), Qt::SkipEmptyParts);
        const QStringList channels = channel.split(QLatin1Char(','), Qt::SkipEmptyParts);
        // SELECT 语法为 <location><channel>，位置码需拼在通道前，
        // 否则会选中该通道的全部 location（如 00BHZ 与 10BHZ 同时到达）
        const QString locationPrefix =
            (location.isEmpty() || location == QLatin1String("*")) ? QString() : location;
        for (const QString &sta : stations) {
            const QString station = sta.trimmed();
            commands += QStringLiteral("STATION %1 %2\r\n").arg(station, network).toUtf8();
            for (const QString &cha : channels)
                commands += QStringLiteral("SELECT %1\r\n").arg(locationPrefix + cha.trimmed()).toUtf8();
            // 序号续传：从该台站最后收到的包之后继续，先补历史再转实时。
            // 序号过旧时服务端自动落到下一可用包；未收到过包的新台站不带 DATA。
            if (m_seqResumeSupported) {
                const QByteArray seq = m_lastSeq.value(network + QLatin1Char('_') + station);
                if (!seq.isEmpty())
                    commands += "DATA " + seq + "\r\n";
            }
        }
    }
    // 只生成单路订阅的选择命令，END 由 sendSelection() 在汇总全部订阅后统一发送。
    return commands;
}

void SeedLinkSource::sendSelection()
{
    // RingServer 只在 END 之前的命令阶段处理 STATION/SELECT，
    // 进入数据流后再发选择命令不应答也不生效，因此每次握手都要带上全部订阅。
    QByteArray commands;
    for (const Subscription &sub : m_subscriptions) {
        SourceConfig cfg;
        cfg.network = sub.network;
        cfg.station = sub.station;
        cfg.channel = sub.channel;
        cfg.location = sub.location;
        commands += buildSelection(cfg);
    }
    commands += "END\r\n";
    sendLine(commands);
    setStatus(QStringLiteral("已发送订阅请求（%1 路）").arg(m_subscriptions.size()));
}

void SeedLinkSource::addSubscription(const SourceConfig &config)
{
    m_subscriptions.append({config.network, config.station, config.channel, config.location});

    // 复用同一连接与同一实例，但必须重新协商：服务端在数据流中不接受新选择。
    // 重连只重置协议状态，WaveformModel 中已有波形保留，新数据按时间戳续接合并。
    setStatus(QStringLiteral("已并入订阅 %1，重新协商连接（共 %2 路）")
                  .arg(config.station)
                  .arg(m_subscriptions.size()));
    if (isRunning()) {
        m_manualReconnect = true;
        connectToServer();
    }
}

void SeedLinkSource::handleData(const QByteArray &payload, const QByteArray &sequence)
{
    QVector<SampleBlock> blocks = m_stream.feed(payload);
    if (blocks.isEmpty())
        return;
    // 任何数据包都算连接活性，与位置码过滤无关（过滤掉不该触发停滞提示）
    m_lastPacketMs = QDateTime::currentMSecsSinceEpoch();

    // 按台站记录最后包序号，重连时据此续传，补齐断开期间的数据
    if (!sequence.isEmpty()) {
        const TraceId &id = blocks.first().id;
        m_lastSeq[id.network + QLatin1Char('_') + id.station] = sequence;
    }

    // 位置码过滤：SeedLink 的 SELECT 无法只选空位置码（只写通道等于全部位置），
    // 因此服务端可能把同一通道的多个位置码一并推来，这里按订阅语义再筛一次：
    // 位置栏留空 = 只要空位置码，"*" = 不限，其它 = 精确匹配。
    QVector<SampleBlock> kept;
    kept.reserve(blocks.size());
    for (const SampleBlock &block : blocks) {
        if (!acceptsStream(block.id))
            continue;
        kept.append(block);
    }
    if (kept.isEmpty())
        return;
    blocks = kept;

    m_lastDataMs = QDateTime::currentMSecsSinceEpoch();
    ++m_dataPackets;

    // 先攒着，100 ms 后统一发一次信号（见 flushPending）
    m_pendingBlocks += blocks;
    m_pendingInfos.reserve(m_pendingInfos.size() + blocks.size());
    for (const SampleBlock &block : blocks) {
        ChannelInfo info;
        info.id = block.id;
        info.sampleRate = block.sampleRate;
        info.startMs = block.startMs;
        info.endMs = block.endMs();
        info.streaming = true;
        m_pendingInfos.append(info);
    }
    if (m_flush && !m_flush->isActive())
        m_flush->start();
}

void SeedLinkSource::flushPending()
{
    if (m_pendingBlocks.isEmpty())
        return;

    QVector<SampleBlock> blocks;
    blocks.swap(m_pendingBlocks);
    QVector<ChannelInfo> infos;
    infos.swap(m_pendingInfos);

    emit blocksReady(blocks);
    emit channelsReady(infos);
    setStatus(QStringLiteral("实时接收 · %1 包 · %2")
                  .arg(m_dataPackets)
                  .arg(TimeUtil::clock(m_lastDataMs)));
}

} // namespace sw
