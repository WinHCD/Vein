#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace sw {

/// miniSEED 数据记录头（已解析并转换为应用内部单位）
struct SeedHeader
{
    TraceId id;
    qint64 startMs = 0;
    double sampleRate = 0.0;
    int sampleCount = 0;
    int recordLength = 512;
    int dataOffset = 0;
    int encoding = 0;        ///< 0=int16 1=int32 3=float32 4=float64 10=STEIM1 11=STEIM2
    bool bigEndian = true;
    int microSeconds = 0;    ///< blockette 1001 微秒
    int quality = 0;         ///< 'D' 'R' 'Q' 'M'
};

/**
 * miniSEED 读取器。
 *
 * 支持固定头 + blockette 1000/1001/100 解析，以及 int16/int32/float32/float64
 * 与 STEIM1/STEIM2 四种编码解码；提供流式增量解析（MiniSeedStream），
 * 用于 SeedLink 实时数据与 FDSN 返回体。
 */
class MiniSeedReader
{
public:
    static bool isDataRecord(const QByteArray &data, int offset = 0);
    static bool parseHeader(const QByteArray &record, SeedHeader &header, QString *error = nullptr);
    static QVector<float> decodeSamples(const QByteArray &record, const SeedHeader &header);
    static QVector<SampleBlock> parseRecords(const QByteArray &data, int *consumed = nullptr,
                                             QString *error = nullptr);
};

/// 增量流式解析器：缓存半包，凑齐整条记录后输出
class MiniSeedStream
{
public:
    QVector<SampleBlock> feed(const QByteArray &chunk);
    void reset() { m_buffer.clear(); }
    int bufferedBytes() const { return m_buffer.size(); }

private:
    QByteArray m_buffer;
};

} // namespace sw
