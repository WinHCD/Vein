#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QVector>

namespace sw {

/**
 * SEED 卷（Volume）读取器。
 *
 * SEED 卷由 4096 字节逻辑记录组成，包含控制头与数据记录。实际使用中
 * 大量文件是"控制头 + 4096 字节数据记录"的混合体，本读取器逐字节扫描
 * 数据记录签名并复用 miniSEED 解码器，可同时兼容：
 *   - 标准 SEED 卷（含控制头）
 *   - 多记录拼接的 miniSEED 文件
 */
class SeedVolumeReader
{
public:
    static bool isSeedVolume(const QByteArray &data);
    static QVector<SampleBlock> parse(const QByteArray &data, QString *error = nullptr);
};

} // namespace sw
