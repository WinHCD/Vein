#include "data/WwsSource.h"

#include "core/TimeUtil.h"
#include "format/MiniSeed.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QUrlQuery>

namespace sw {

WwsSource::WwsSource(const SourceConfig &config, QObject *parent)
    : HttpWaveSource(config, parent)
{
}

QUrl WwsSource::buildDataUrl(const SourceConfig &config, qint64 startMs, qint64 endMs) const
{
    QString base = config.endpoint.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("https://www.iris.washington.edu");

    QUrl url(base + QStringLiteral("/ws/query"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("req"), QStringLiteral("wavepanel"));
    query.addQueryItem(QStringLiteral("net"), config.network);
    query.addQueryItem(QStringLiteral("sta"), config.station);
    query.addQueryItem(QStringLiteral("loc"), config.location);
    query.addQueryItem(QStringLiteral("cha"), config.channel);
    query.addQueryItem(QStringLiteral("start"), TimeUtil::iso(startMs));
    query.addQueryItem(QStringLiteral("end"), TimeUtil::iso(endMs));
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("miniseed"));
    url.setQuery(query);
    return url;
}

QString WwsSource::processPayload(const QByteArray &payload)
{
    if (payload.size() > 64 && MiniSeedReader::isDataRecord(payload, 0)) {
        int consumed = 0;
        QString error;
        const QVector<SampleBlock> blocks = MiniSeedReader::parseRecords(payload, &consumed, &error);
        if (blocks.isEmpty())
            return error.isEmpty() ? QStringLiteral("WWS 返回体解析失败") : error;
        publishBlocks(blocks);
        publishChannelInfo(blocks);
        return QString();
    }
    return parseTextPayload(payload);
}

QString WwsSource::parseTextPayload(const QByteArray &payload)
{
    const QString text = QString::fromLatin1(payload);
    const QStringList lines = text.split(QLatin1Char('\n'));

    const QRegularExpression numberPattern(QStringLiteral("^[-+0-9.eE,;\\s]+$"));
    QVector<SampleBlock> blocks;

    TraceId id;
    double rate = 0.0;
    qint64 headerStartMs = 0;
    QVector<float> values;

    auto flush = [&]() {
        if (id.isValid() && rate > 0.0 && !values.isEmpty()) {
            SampleBlock block;
            block.id = id;
            block.startMs = headerStartMs;   ///< 为 0 时后续按"当前时间 - 时长"回退
            block.sampleRate = rate;
            block.samples = values;
            blocks.append(block);
        }
        values.clear();
    };

    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;

        if (numberPattern.match(line).hasMatch()) {
            const QStringList parts =
                line.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
            bool allNumeric = true;
            for (const QString &part : parts) {
                bool ok = false;
                const float v = part.toFloat(&ok);
                if (!ok) {
                    allNumeric = false;
                    break;
                }
                values.append(v);
            }
            if (allNumeric)
                continue;
        }

        // 头行：<net> <sta> <loc> <cha> <rate> [start] [nsamp]
        const QStringList tokens =
            line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (tokens.size() >= 5) {
            bool rateOk = false;
            const double candidateRate = tokens.at(4).toDouble(&rateOk);
            if (rateOk && candidateRate > 0.0) {
                flush();
                id.network = tokens.at(0);
                id.station = tokens.at(1);
                id.location = tokens.at(2) == QLatin1String("--") ? QString() : tokens.at(2);
                id.channel = tokens.at(3);
                rate = candidateRate;
                headerStartMs = 0;
                if (tokens.size() >= 6)
                    headerStartMs = TimeUtil::parseIso(tokens.at(5));
            }
        }
    }
    flush();

    if (blocks.isEmpty())
        return QStringLiteral("WWS 返回内容无法解析");

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (SampleBlock &block : blocks) {
        if (block.startMs <= 0)
            block.startMs = now - qint64(double(block.samples.size()) / block.sampleRate * 1000.0);
    }

    publishBlocks(blocks);
    publishChannelInfo(blocks);
    return QString();
}

} // namespace sw
