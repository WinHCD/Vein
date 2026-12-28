#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace sw {

/// 台站通道四元组标识：NET.STA.LOC.CHA
struct TraceId
{
    QString network;
    QString station;
    QString location;
    QString channel;

    QString toString() const
    {
        return network + QLatin1Char('.') + station + QLatin1Char('.')
            + location + QLatin1Char('.') + channel;
    }

    bool isValid() const { return !station.isEmpty(); }

    bool operator==(const TraceId &o) const
    {
        return network == o.network && station == o.station
            && location == o.location && channel == o.channel;
    }
    bool operator!=(const TraceId &o) const { return !(*this == o); }
};

inline size_t qHash(const TraceId &id, size_t seed = 0)
{
    return ::qHash(id.toString(), seed);
}

/// 通道元数据（台站信息展示、参数标注、导出头段均复用该结构）
struct ChannelInfo
{
    TraceId id;
    double sampleRate = 0.0;
    qint64 startMs = 0;      ///< 当前已加载数据起始时间（epoch ms）
    qint64 endMs = 0;        ///< 当前已加载数据结束时间
    double latitude = 0.0;
    double longitude = 0.0;
    double elevation = 0.0;
    double azimuth = 0.0;
    double dip = 0.0;
    double scaleFactor = 0.0; ///< 灵敏度 / 标定因子（counts per unit）；0 表示数据源未提供响应信息
    double gain = 1.0;        ///< 显示增益（用户可调，不参与数据存储）
    QString unit = QStringLiteral("counts");
    QString sensorDescription;
    QString responseSummary;
    bool streaming = false;
    /// 是否带有真实台站元数据（数据首包生成的占位信息为 false，合并时不得覆盖已有元数据）
    bool hasStationMeta = false;
};

/// 一个连续采样段（同一采样率、无中断）
struct SampleBlock
{
    TraceId id;
    qint64 startMs = 0;
    double sampleRate = 0.0;
    QVector<float> samples;

    bool isValid() const
    {
        return id.isValid() && sampleRate > 0.0 && !samples.isEmpty();
    }
    qint64 endMs() const
    {
        return startMs + qint64(double(samples.size()) / sampleRate * 1000.0);
    }
};

/// 屏幕像素列的波形包络，用于高性能绘制
struct ColumnEnvelope
{
    float minValue = 0.0f;
    float maxValue = 0.0f;
    float firstValue = 0.0f;
    float lastValue = 0.0f;
    bool valid = false;
};

enum class SourceKind {
    Demo = 0,
    FdsnWs,
    Wws,
    SeedLink,
    Earthworm,
    LocalFile
};

struct SourceConfig
{
    SourceKind kind = SourceKind::FdsnWs;
    QString name;
    QString endpoint;        ///< 基础 URL 或 host:port
    QString network = QStringLiteral("*");
    QString station = QStringLiteral("*");
    QString location = QStringLiteral("*");
    QString channel = QStringLiteral("BH?");
    int durationSeconds = 600;   ///< 每次请求 / 初始回填时长
    int refreshSeconds = 5;      ///< 轮询周期（SeedLink 忽略）
    bool realtime = true;
    QStringList files;           ///< 本地文件源使用
    int demoChannels = 12;
};

} // namespace sw

Q_DECLARE_METATYPE(sw::SampleBlock)
Q_DECLARE_METATYPE(QVector<sw::SampleBlock>)
Q_DECLARE_METATYPE(sw::ChannelInfo)
Q_DECLARE_METATYPE(QVector<sw::ChannelInfo>)
Q_DECLARE_METATYPE(sw::SourceConfig)
