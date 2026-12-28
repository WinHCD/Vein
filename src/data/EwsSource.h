#pragma once

#include "data/IDataSource.h"

#include <QTcpSocket>

class QTimer;

namespace sw {

/**
 * Earthworm Wave Server（EWS，默认端口 16022）数据源。
 *
 * 采用 wave_serverV 文本命令 + 二进制回包协议：
 *   GetMenu            → 通道目录（SCNL / 可用时间窗 / 采样率 / pin 号）
 *   GetData <pin> ...  → 64 字节包头 + int32 大端采样值
 * 客户端按 refreshSeconds 周期轮询增量数据，断链自动重连。
 *
 * 由于不同发行版 wave_serverV 的目录行字段顺序存在差异，parseMenu 采用
 * 带校验的容错解析；parseDataFrames 同时兼容 48 / 64 字节包头。
 */
class EwsSource : public IDataSource
{
    Q_OBJECT
public:
    explicit EwsSource(const SourceConfig &config, QObject *parent = nullptr);

    QString displayName() const override { return m_config.name; }
    SourceKind kind() const override { return SourceKind::Earthworm; }
    QString endpoint() const override { return m_config.endpoint; }

    void start() override;
    void stop() override;

    /// 在同一条 EWS 连接上追加台站订阅（多个台站共用一个连接）
    void addSubscription(const SourceConfig &config);

    struct MenuEntry
    {
        TraceId id;
        qint64 startMs = 0;
        qint64 endMs = 0;
        double rate = 0.0;
        int pin = 0;
    };
    struct DataPacket
    {
        TraceId id;
        qint64 startMs = 0;
        QVector<float> samples;
    };

    /// 协议解析（静态方法，便于单元测试与复用）
    static QVector<MenuEntry> parseMenu(const QByteArray &text);
    static QVector<DataPacket> parseDataFrames(const QByteArray &raw, int *consumed = nullptr);
    static QString formatRequestTime(qint64 ms);

private:
    void connectToServer();
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void requestMenu();
    void requestData();
    /// 按全部订阅重算通道目录（目录只解析一次，追加订阅时在此扩充）
    void rebuildMenu();
    static void parseEndpoint(const QString &endpoint, QString &host, quint16 &port);

    SourceConfig m_config;
    QVector<SourceConfig> m_subs;
    QTcpSocket *m_socket = nullptr;
    QTimer *m_menuTimer = nullptr;
    QTimer *m_pollTimer = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    QByteArray m_buffer;
    QVector<MenuEntry> m_menuAll;
    QVector<MenuEntry> m_menu;
    bool m_menuDone = false;
    qint64 m_lastEndMs = 0;
};

} // namespace sw
