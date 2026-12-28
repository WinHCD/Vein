#pragma once

#include "core/Types.h"

#include <QString>
#include <QVector>

namespace sw {

/// 导出用通道数据（连续采样块已拼接）
struct ExportTrace
{
    TraceId id;
    double sampleRate = 0.0;
    qint64 startMs = 0;
    QVector<float> samples;   ///< 可能由多个连续样本块拼接而成
    ChannelInfo info;
};

/**
 * 数据导出服务：miniSEED / SAC / CSV。
 *
 * miniSEED 采用 512 字节记录 + blockette 1000（float32 编码），
 * 单条记录 114 个采样点，可被 ObsPy、libmseed、Swarm 直接读取。
 * SAC 输出标准 632 字节头 + float32 数据段（大端）。
 */
class ExportService
{
public:
    static bool writeMiniSeed(const QString &path, const QVector<ExportTrace> &traces,
                              QString *error = nullptr);
    static bool writeSac(const QString &directory, const QVector<ExportTrace> &traces,
                         QString *error = nullptr);
    static bool writeCsv(const QString &path, const QVector<ExportTrace> &traces,
                         QString *error = nullptr);

    /// 拼接触口：把多个采样块合并为一条连续波形（用于导出）
    static ExportTrace merge(const TraceId &id, double sampleRate,
                             const QVector<SampleBlock> &blocks, const ChannelInfo &info);
};

} // namespace sw
