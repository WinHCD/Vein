#include "format/WaveformReader.h"

#include "format/MiniSeed.h"
#include "format/Sac.h"
#include "format/SeedVolume.h"

#include <QFile>
#include <QFileInfo>

namespace sw {

QStringList WaveformReader::supportedExtensions()
{
    return {QStringLiteral("mseed"), QStringLiteral("miniseed"), QStringLiteral("seed"),
            QStringLiteral("sac"),    QStringLiteral("ms"),       QStringLiteral("seis")};
}

QStringList WaveformReader::supportedFilter()
{
    return {QStringLiteral("地震波形 (*.mseed *.miniseed *.seed *.sac *.ms *.seis)"),
            QStringLiteral("所有文件 (*)")};
}

QString WaveformReader::detectFormat(const QByteArray &data)
{
    if (SacReader::isSac(data))
        return QStringLiteral("SAC");
    if (MiniSeedReader::isDataRecord(data, 0))
        return QStringLiteral("miniSEED");
    if (SeedVolumeReader::isSeedVolume(data))
        return QStringLiteral("SEED");
    // 偏移搜索，兼容带前置 XML/文本头的文件
    const int limit = qMin(data.size() - 64, 8192);
    for (int i = 0; i < limit; ++i) {
        if (MiniSeedReader::isDataRecord(data, i))
            return QStringLiteral("miniSEED");
    }
    return QString();
}

QVector<SampleBlock> WaveformReader::readData(const QByteArray &data, const QString &hintName,
                                              QString *error)
{
    const QString format = detectFormat(data);
    if (format == QLatin1String("SAC")) {
        QVector<SampleBlock> blocks = SacReader::parse(data, nullptr, error);
        if (!blocks.isEmpty() && blocks.first().id.station.isEmpty()) {
            blocks.first().id.station = QFileInfo(hintName).completeBaseName();
        }
        return blocks;
    }
    if (format == QLatin1String("miniSEED")) {
        int consumed = 0;
        QVector<SampleBlock> blocks = MiniSeedReader::parseRecords(data, &consumed, error);
        if (!blocks.isEmpty())
            return blocks;
    }
    if (format == QLatin1String("SEED") || format.isEmpty()) {
        QVector<SampleBlock> blocks = SeedVolumeReader::parse(data, error);
        if (!blocks.isEmpty())
            return blocks;
    }
    if (error && error->isEmpty())
        *error = QStringLiteral("无法识别的波形文件格式");
    return {};
}

QVector<SampleBlock> WaveformReader::readFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法打开文件: %1").arg(file.errorString());
        return {};
    }
    const QByteArray data = file.readAll();
    file.close();
    if (data.isEmpty()) {
        if (error)
            *error = QStringLiteral("文件内容为空");
        return {};
    }
    return readData(data, path, error);
}

} // namespace sw
