#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace sw {

/// SAC 二进制波形读取器（支持大端/小端自动识别）
class SacReader
{
public:
    static bool isSac(const QByteArray &data);
    static QVector<SampleBlock> parse(const QByteArray &data, ChannelInfo *info = nullptr,
                                      QString *error = nullptr);
};

} // namespace sw
