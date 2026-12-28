#include "format/Steim.h"

#include <QtEndian>

namespace sw {

namespace {

inline quint32 wordAt(const QByteArray &data, int offset)
{
    return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

/// 按位宽做符号扩展（与 libmseed 的 (v ^ mask) - mask 等价）
inline qint32 signExtend(quint32 value, int bits)
{
    const quint32 mask = 1u << (bits - 1);
    return qint32((value ^ mask) - mask);
}

/**
 * STEIM 帧结构（SEED 2.4 规约）：
 *   - 每帧 64 字节 = 16 个 32 位字；
 *   - 第 0 个字存放 16 个 2 位标签（第 i 个标签位于 bit(30-2i)），
 *     每个标签描述一个数据字的拆分方式；
 *   - 首帧的第 1、2 个字分别为 X0（首样本）与 Xn（末样本校验值），数据字从第 3 个开始；
 *   - 后续帧没有 X0/Xn，数据字从第 1 个开始；
 *   - 首帧第一个"差值槽位"并不存差值，而是直接写入 X0。
 */
struct SteimCursor {
    const QByteArray &data;
    int offset;
    int byteCount;
    int expected;
    QVector<float> &out;
    qint32 previous = 0;
    bool firstSlot = true;

    bool done() const { return out.size() >= expected; }

    void pushSample(qint32 diff)
    {
        if (done())
            return;
        if (firstSlot) {
            firstSlot = false; // 首个槽位写入 X0，忽略这里的差值
        } else {
            previous += diff;
        }
        out.append(float(previous));
    }
};

template <typename DiffResolver>
void decodeFrames(SteimCursor &cursor, DiffResolver resolve)
{
    const int frames = cursor.byteCount / 64;
    for (int f = 0; f < frames && !cursor.done(); ++f) {
        const int base = cursor.offset + f * 64;
        if (base + 64 > cursor.data.size())
            break;

        const quint32 nibbles = wordAt(cursor.data, base);
        const int startWord = (f == 0) ? 3 : 1;
        if (f == 0) {
            cursor.previous = qint32(wordAt(cursor.data, base + 4)); // X0
            // 首个差值槽位写入 X0 而非累加，因此这里不立即输出，交给 emit 处理
        }

        for (int w = startWord; w < 16 && !cursor.done(); ++w) {
            const quint32 word = wordAt(cursor.data, base + w * 4);
            const int nibble = int((nibbles >> (30 - 2 * w)) & 0x3u);
            if (nibble == 0)
                continue;
            resolve(cursor, nibble, word);
        }
    }
}

} // namespace

void decodeSteim1(const QByteArray &data, int offset, int byteCount, int expectedSamples,
                  QVector<float> &out)
{
    if (expectedSamples <= 0 || byteCount < 64 || offset < 0)
        return;
    out.reserve(expectedSamples);

    SteimCursor cursor{data, offset, byteCount, expectedSamples, out};
    decodeFrames(cursor, [](SteimCursor &c, int nibble, quint32 word) {
        switch (nibble) {
        case 1: // 4 × 8 位差值
            c.pushSample(qint32(qint8(word >> 24)));
            if (c.done()) return;
            c.pushSample(qint32(qint8(word >> 16)));
            if (c.done()) return;
            c.pushSample(qint32(qint8(word >> 8)));
            c.pushSample(qint32(qint8(word)));
            break;
        case 2: // 2 × 16 位差值
            c.pushSample(qint32(qint16(word >> 16)));
            c.pushSample(qint32(qint16(word)));
            break;
        default: // 1 × 32 位差值
            c.pushSample(qint32(word));
            break;
        }
    });
}

void decodeSteim2(const QByteArray &data, int offset, int byteCount, int expectedSamples,
                  QVector<float> &out)
{
    if (expectedSamples <= 0 || byteCount < 64 || offset < 0)
        return;
    out.reserve(expectedSamples);

    SteimCursor cursor{data, offset, byteCount, expectedSamples, out};
    decodeFrames(cursor, [](SteimCursor &c, int nibble, quint32 word) {
        if (nibble == 1) { // 4 × 8 位差值
            c.pushSample(qint32(qint8(word >> 24)));
            if (c.done()) return;
            c.pushSample(qint32(qint8(word >> 16)));
            if (c.done()) return;
            c.pushSample(qint32(qint8(word >> 8)));
            c.pushSample(qint32(qint8(word)));
            return;
        }

        const quint32 dnib = (word >> 30) & 0x3u;
        if (nibble == 2) {
            switch (dnib) {
            case 1: // 1 × 30 位
                c.pushSample(signExtend(word & 0x3fffffffu, 30));
                break;
            case 2: // 2 × 15 位
                c.pushSample(signExtend((word >> 15) & 0x7fffu, 15));
                c.pushSample(signExtend(word & 0x7fffu, 15));
                break;
            case 3: // 3 × 10 位
                c.pushSample(signExtend((word >> 20) & 0x3ffu, 10));
                if (c.done()) return;
                c.pushSample(signExtend((word >> 10) & 0x3ffu, 10));
                c.pushSample(signExtend(word & 0x3ffu, 10));
                break;
            default:
                break; // dnib=00 未定义
            }
            return;
        }

        switch (dnib) {
        case 0: // 5 × 6 位
            for (int i = 0; i < 5 && !c.done(); ++i)
                c.pushSample(signExtend((word >> (24 - i * 6)) & 0x3fu, 6));
            break;
        case 1: // 6 × 5 位
            for (int i = 0; i < 6 && !c.done(); ++i)
                c.pushSample(signExtend((word >> (25 - i * 5)) & 0x1fu, 5));
            break;
        case 2: // 7 × 4 位
            for (int i = 0; i < 7 && !c.done(); ++i)
                c.pushSample(signExtend((word >> (24 - i * 4)) & 0x0fu, 4));
            break;
        default:
            break; // dnib=11 未定义
        }
    });
}

} // namespace sw
