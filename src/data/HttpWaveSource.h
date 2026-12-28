#pragma once

#include "data/IDataSource.h"

#include <QHash>
#include <QSet>
#include <QUrl>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace sw {

/**
 * HTTP 轮询型数据源基类（FDSNWS / WWS 共用）。
 *
 * 派生类只需描述"如何构造请求 URL"与"如何解析返回体"，
 * 轮询调度、超时、错误回调、台站元数据拉取由本类统一处理。
 *
 * 同一服务器的多个台站并入同一个实例轮询（addSubscription），
 * 共用同一个 QNetworkAccessManager，即复用同一条 HTTP 长连接。
 */
class HttpWaveSource : public IDataSource
{
    Q_OBJECT
public:
    explicit HttpWaveSource(const SourceConfig &config, QObject *parent = nullptr);

    QString displayName() const override { return m_config.name; }
    QString endpoint() const override { return m_config.endpoint; }

    void start() override;
    void stop() override;

    /// 在同一服务器上追加台站/通道订阅，复用同一条 HTTP 连接
    void addSubscription(const SourceConfig &config);

protected:
    virtual QUrl buildDataUrl(const SourceConfig &config, qint64 startMs, qint64 endMs) const = 0;
    virtual QUrl buildStationUrl(const SourceConfig &config) const
    {
        Q_UNUSED(config)
        return QUrl();
    }
    /// 解析数据返回体；返回值为错误描述（空表示成功）
    virtual QString processPayload(const QByteArray &payload) = 0;

    /// 主订阅配置
    const SourceConfig &config() const { return m_config; }
    /// 当前正在轮询的订阅（多订阅共用一个连接时用于区分台站）
    const SourceConfig &activeConfig() const;

    void setRequestTimeout(int ms) { m_timeoutMs = ms; }
    void setPollIntervalSeconds(int seconds);

    void requestStations();
    /// 按当前订阅的位置码过滤后发出波形，并推进该订阅的续接点
    void publishBlocks(const QVector<SampleBlock> &blocks);
    /// 仅对尚未上报过的通道发出元数据
    void publishChannelInfo(const QVector<SampleBlock> &blocks);
    /// 按通道更新续接点：取所有通道数据末端的最小值，落后通道的区间会被回填
    void updateResumePoint(const QVector<SampleBlock> &blocks);
    /// 诊断日志写入应用私有目录（Android 上 Qt 日志不进 logcat，用 run-as 读取）
    void diagLog(const QString &line) const;

private:
    void poll();
    void issueNext();
    bool issueDataRequest(int index);
    void onDataReply(QNetworkReply *reply);
    void onStationReply(QNetworkReply *reply);
    void handleStationXml(const QByteArray &xml);
    /// Android 上 Qt 缺少 OpenSSL 时，https 改走系统网络栈
    bool needsSystemHttps(const QUrl &url) const;
    void scheduleNext(int seconds);

    SourceConfig m_config;
    QVector<SourceConfig> m_subs;
    QVector<qint64> m_subEndMs;
    QVector<QHash<QString, qint64>> m_channelEnds;
    QVector<bool> m_subStationRequested;
    QSet<QString> m_publishedIds;
    QNetworkAccessManager *m_nam = nullptr;
    QTimer *m_timer = nullptr;
    int m_pollSeconds = 5;
    int m_timeoutMs = 20000;
    int m_activeSub = -1;
    int m_pollCount = 0;
};

} // namespace sw
