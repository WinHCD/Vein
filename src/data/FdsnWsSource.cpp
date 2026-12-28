#include "data/FdsnWsSource.h"

#include "core/TimeUtil.h"
#include "format/MiniSeed.h"

#include <QDebug>
#include <QUrlQuery>

namespace sw {

FdsnWsSource::FdsnWsSource(const SourceConfig &config, QObject *parent)
    : HttpWaveSource(config, parent)
{
}

QUrl FdsnWsSource::serviceUrl(const SourceConfig &config, const QString &service) const
{
    QString base = config.endpoint.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("https://service.earthscope.org");

    // 允许用户填写 "https://host" 或 "https://host/fdsnws" 两种形式
    if (!base.contains(QStringLiteral("/fdsnws")))
        base += QStringLiteral("/fdsnws");
    return QUrl(base + QLatin1Char('/') + service);
}

QUrl FdsnWsSource::buildDataUrl(const SourceConfig &config, qint64 startMs, qint64 endMs) const
{
    QUrl url = serviceUrl(config, QStringLiteral("dataselect/1/query"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("net"), config.network);
    query.addQueryItem(QStringLiteral("sta"), config.station);
    query.addQueryItem(QStringLiteral("loc"), config.location);
    query.addQueryItem(QStringLiteral("cha"), config.channel);
    query.addQueryItem(QStringLiteral("starttime"), TimeUtil::iso(startMs));
    query.addQueryItem(QStringLiteral("endtime"), TimeUtil::iso(endMs));
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("miniseed"));
    query.addQueryItem(QStringLiteral("nodata"), QStringLiteral("204"));
    url.setQuery(query);
    return url;
}

QUrl FdsnWsSource::buildStationUrl(const SourceConfig &config) const
{
    QUrl url = serviceUrl(config, QStringLiteral("station/1/query"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("net"), config.network);
    query.addQueryItem(QStringLiteral("sta"), config.station);
    query.addQueryItem(QStringLiteral("cha"), config.channel);
    query.addQueryItem(QStringLiteral("level"), QStringLiteral("channel"));
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("xml"));
    url.setQuery(query);
    return url;
}

QString FdsnWsSource::processPayload(const QByteArray &payload)
{
    if (payload.trimmed().startsWith('<')) {
        // 部分服务在无数据时返回 XML 错误描述
        return QStringLiteral("服务返回：%1")
            .arg(QString::fromUtf8(payload.left(160)).simplified());
    }

    int consumed = 0;
    QString error;
    const QVector<SampleBlock> blocks = MiniSeedReader::parseRecords(payload, &consumed, &error);
    // 诊断：对照请求区间与实际解析出的时间覆盖，定位波形断记是取数还是解析导致
    qint64 minStart = 0;
    qint64 maxEnd = 0;
    for (const SampleBlock &b : blocks) {
        if (minStart == 0 || b.startMs < minStart)
            minStart = b.startMs;
        if (b.endMs() > maxEnd)
            maxEnd = b.endMs();
    }
    diagLog(QStringLiteral("响应 bytes=%1 consumed=%2 blocks=%3 覆盖 %4 ~ %5 err=%6")
                .arg(payload.size())
                .arg(consumed)
                .arg(blocks.size())
                .arg(TimeUtil::iso(minStart), TimeUtil::iso(maxEnd), error));
    if (blocks.isEmpty())
        return error.isEmpty() ? QStringLiteral("返回体中无波形记录") : error;

    publishBlocks(blocks);
    publishChannelInfo(blocks);
    return QString();
}

} // namespace sw
