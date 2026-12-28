#pragma once

#include <QByteArray>
#include <QVector>

namespace sw {

/// STEIM1 / STEIM2 差值压缩解码
void decodeSteim1(const QByteArray &data, int offset, int byteCount, int expectedSamples,
                  QVector<float> &out);
void decodeSteim2(const QByteArray &data, int offset, int byteCount, int expectedSamples,
                  QVector<float> &out);

} // namespace sw
