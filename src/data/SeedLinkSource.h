#pragma once

#include "data/IDataSource.h"
#include "format/MiniSeed.h"

#include <QByteArray>
#include <QHash>
#include <QTcpSocket>

class QTimer;

namespace sw {

/**
 * SeedLink 实时流数据源（TCP 18000）。
 *
 * 协议流程：
 *   HELLO → INFO(HELLO) → STATION / SELECT（或 DATA 通配订阅）→ END → 数据包流
 * 数据包为 8 字节包头（"SL" + 序号 + 长度 + 类型），'D' 包体为 miniSEED 记录。
 *
 * 断链自动重连，采用增量 miniSEED 解析器处理跨包记录。
 */
class SeedLinkSource : public IDataSource
{
    Q_OBJECT
public:
    explicit SeedLinkSource(const SourceConfig &config, QObject *parent = nullptr);

    QString displayName() const override { return m_config.name; }
    SourceKind kind() const override { return SourceKind::SeedLink; }
    QString endpoint() const override { return m_config.endpoint; }

    void start() override;
    void stop() override;

    /// 在同一条连接上追加台站订阅（多个台站共用一个 SeedLink 连接）
    void addSubscription(const SourceConfig &config);

    /// 供单元测试使用的协议编解码（静态，无网络依赖）
    struct Packet
    {
        char type = 0;
        QByteArray sequence; ///< v3 包头 6 位序号（原样保留，用于 DATA 续传）
        QByteArray payload;
    };
    static QVector<Packet> splitPackets(QByteArray &buffer);
    /// 从 miniSEED 固定头 + blockette 1000 推导记录长度，非 miniSEED 返回 0
    static int miniSeedRecordLength(const QByteArray &data);

private:
    /// 同一条连接上的一条订阅（一个台站 / 通道 / 位置码组合）
    struct Subscription
    {
        QString network;
        QString station;
        QString channel;
        QString location;
    };

    void connectToServer();
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void checkDataStall();
    /// 回前台 / 冻结恢复后的连接自愈：断链立即重连，疑似半开连接在宽限期后强制重连
    void resumeFromBackground();
    void onResumeGraceTimeout();
    /// 连接尝试超时（系统默认要 30 秒以上，恢复期间会显得"一直不恢复"）
    void onConnectTimeout();
    /// 心跳：用真实时钟跨度检测事件循环被冻结（系统休眠、进程被挂起）
    void checkFreezeJump();
    void diagLog(const QString &line) const;
    void sendLine(const QByteArray &line);
    void processBuffer();
    void handleInfo(const QByteArray &text);
    void handleData(const QByteArray &payload, const QByteArray &sequence);
    /// 把短时间内的多个包合并成一次信号（通配订阅时服务端会成批推送）
    void flushPending();
    void sendSelection();
    /// 构造单路订阅的选择命令（STATION/SELECT 或 DATA，不含 END，END 由 sendSelection 统一追加）
    QByteArray buildSelection(const SourceConfig &config) const;
    static void parseEndpoint(const QString &endpoint, QString &host, quint16 &port);
    static bool wildMatch(const QString &pattern, const QString &value);
    /// 判断该流是否属于本连接的任一订阅（位置码：留空 = 只要空位置码，"*" = 不限）
    bool acceptsStream(const TraceId &id) const;

    SourceConfig m_config;
    QTcpSocket *m_socket = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    QTimer *m_watchdog = nullptr;
    QTimer *m_heartbeat = nullptr;
    QTimer *m_resumeGrace = nullptr;
    QTimer *m_connectTimeout = nullptr;
    qint64 m_lastTickMs = 0;
    qint64 m_resumeMarkMs = 0;
    qint64 m_connectAttemptMs = 0;
    qint64 m_connectedAtMs = 0;
    qint64 m_lastPacketMs = 0;
    QByteArray m_buffer;
    MiniSeedStream m_stream;
    QTimer *m_flush = nullptr;
    QVector<SampleBlock> m_pendingBlocks;
    QVector<ChannelInfo> m_pendingInfos;
    bool m_helloDone = false;
    QVector<Subscription> m_subscriptions;
    bool m_started = false;
    bool m_manualReconnect = false;
    /// 各台站最后收到的包序号（NET_STA -> 序号），重连时用 DATA <seq> 无损续传
    QHash<QString, QByteArray> m_lastSeq;
    /// 服务端不支持序号续传时降级为纯实时（收到 sequence 相关 ERROR 后置 false）
    bool m_seqResumeSupported = true;
    int m_dataPackets = 0;
    qint64 m_lastDataMs = 0;
};

} // namespace sw
