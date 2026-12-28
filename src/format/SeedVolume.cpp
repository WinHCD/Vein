#include "format/SeedVolume.h"

#include "format/MiniSeed.h"

#include <algorithm>

namespace sw {

bool SeedVolumeReader::isSeedVolume(const QByteArray &data)
{
    if (data.size() < 4096)
        return false;
    // SEED 控制头：第 7 个字符为 'V'（Volume 标识），第 8 字符为空格
    // 典型形态 "000001V ..."
    if (data.size() > 8 && (data.at(6) == 'V' || data.at(7) == 'V'))
        return true;
    // 4096 字节记录边界上出现合法数据记录也视为 SEED / miniSEED 拼接
    return MiniSeedReader::isDataRecord(data, 0);
}

QVector<SampleBlock> SeedVolumeReader::parse(const QByteArray &data, QString *error)
{
    QVector<SampleBlock> blocks;
    int offset = 0;
    int scanned = 0;

    while (offset + 64 <= data.size()) {
        if (MiniSeedReader::isDataRecord(data, offset)) {
            const QByteArray probe = data.mid(offset, qMin(data.size() - offset, 65536));
            SeedHeader header;
            if (!MiniSeedReader::parseHeader(probe, header)) {
                ++offset;
                continue;
            }
            if (data.size() - offset < header.recordLength)
                break;
            const QByteArray record = data.mid(offset, header.recordLength);
            SampleBlock block;
            block.id = header.id;
            block.startMs = header.startMs;
            block.sampleRate = header.sampleRate;
            block.samples = MiniSeedReader::decodeSamples(record, header);
            if (!block.samples.isEmpty())
                blocks.append(block);
            offset += header.recordLength;
            scanned = 0;
            continue;
        }

        // 控制头区：以 4096 为步长快速跳过，减少无效扫描
        ++offset;
        if (++scanned > 4096) {
            offset = ((offset / 4096) + 1) * 4096;
            scanned = 0;
        }
    }

    if (blocks.isEmpty()) {
        if (error)
            *error = QStringLiteral("no SEED data records found");
        return blocks;
    }
    // 按时间排序，保证拼接文件顺序正确
    std::sort(blocks.begin(), blocks.end(), [](const SampleBlock &a, const SampleBlock &b) {
        return a.startMs < b.startMs;
    });
    return blocks;
}

} // namespace sw
