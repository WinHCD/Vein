#include "core/TimeUtil.h"

#include <QDate>
#include <QTime>

namespace sw {

qint64 TimeUtil::toMs(int year, int dayOfYear, int hour, int minute, int second,
                      int fracTenthMs)
{
    if (year < 1900 || year > 2200 || dayOfYear < 1 || dayOfYear > 366)
        return 0;
    const QDate date = QDate(year, 1, 1).addDays(dayOfYear - 1);
    if (!date.isValid())
        return 0;
    QDateTime dt(date, QTime(hour % 24, minute % 60, second % 60), Qt::UTC);
    return dt.toMSecsSinceEpoch() + qint64(fracTenthMs) / 10;
}

qint64 TimeUtil::parseIso(const QString &text)
{
    QDateTime dt = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(text, Qt::ISODate);
    if (!dt.isValid())
        dt = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!dt.isValid())
        dt = QDateTime::fromString(text, QStringLiteral("yyyyMMddHHmmss"));
    if (!dt.isValid())
        return 0;
    if (dt.timeSpec() == Qt::LocalTime)
        dt.setTimeSpec(Qt::UTC);
    return dt.toMSecsSinceEpoch();
}

QString TimeUtil::iso(qint64 ms, bool withMillis)
{
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(ms, Qt::UTC);
    return dt.toString(withMillis ? QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz")
                                  : QStringLiteral("yyyy-MM-ddTHH:mm:ss"));
}

QString TimeUtil::clock(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, Qt::UTC).toString(QStringLiteral("HH:mm:ss"));
}

QString TimeUtil::stamp(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, Qt::UTC)
        .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

QString TimeUtil::compact(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, Qt::UTC)
        .toString(QStringLiteral("yyyyMMdd_HHmmss"));
}

} // namespace sw
