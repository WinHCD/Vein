#pragma once

#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace sw {

/// SEED / miniSEED 时间与 UTC 毫秒互转工具
class TimeUtil
{
public:
    static qint64 toMs(int year, int dayOfYear, int hour, int minute, int second,
                       int fracTenthMs = 0);
    static qint64 parseIso(const QString &text);
    static QString iso(qint64 ms, bool withMillis = true);
    static QString clock(qint64 ms);              ///< HH:mm:ss
    static QString stamp(qint64 ms);              ///< yyyy-MM-dd HH:mm:ss
    static QString compact(qint64 ms);            ///< yyyyMMdd_HHmmss
};

} // namespace sw
