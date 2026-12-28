#pragma once

#include "core/Types.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace sw {

/// 波形文件格式识别与统一读取入口
class WaveformReader
{
public:
    static QStringList supportedExtensions();
    static QStringList supportedFilter();       ///< 供文件选择对话框使用

    /// 依据文件内容（而非扩展名）自动判别格式并解析
    static QVector<SampleBlock> readFile(const QString &path, QString *error = nullptr);
    static QVector<SampleBlock> readData(const QByteArray &data, const QString &hintName,
                                         QString *error = nullptr);
    static QString detectFormat(const QByteArray &data);
};

} // namespace sw
