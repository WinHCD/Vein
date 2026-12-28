#include "data/LocalFileSource.h"

#include "core/TimeUtil.h"
#include "format/WaveformReader.h"

#include <QFileInfo>

namespace sw {

LocalFileSource::LocalFileSource(const SourceConfig &config, QObject *parent)
    : IDataSource(parent)
    , m_config(config)
{
}

void LocalFileSource::start()
{
    setRunning(true);
    QVector<SampleBlock> allBlocks;
    QVector<ChannelInfo> infos;
    QStringList failures;

    for (const QString &path : m_config.files) {
        QString error;
        setStatus(QStringLiteral("解析 %1 ...").arg(QFileInfo(path).fileName()));
        const QVector<SampleBlock> blocks = WaveformReader::readFile(path, &error);
        if (blocks.isEmpty()) {
            failures.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error));
            continue;
        }
        allBlocks.append(blocks);

        // 合并同一通道的多条记录统计信息
        QHash<QString, int> index;
        for (const SampleBlock &block : blocks) {
            const QString key = block.id.toString();
            if (!index.contains(key)) {
                ChannelInfo info;
                info.id = block.id;
                info.sampleRate = block.sampleRate;
                info.startMs = block.startMs;
                info.endMs = block.endMs();
                info.streaming = false;
                info.responseSummary = QStringLiteral("本地文件 · %1")
                                           .arg(QFileInfo(path).fileName());
                index.insert(key, infos.size());
                infos.append(info);
            } else {
                ChannelInfo &info = infos[index.value(key)];
                info.startMs = qMin(info.startMs, block.startMs);
                info.endMs = qMax(info.endMs, block.endMs());
            }
        }
    }

    if (!infos.isEmpty())
        emit channelsReady(infos);
    if (!allBlocks.isEmpty())
        emit blocksReady(allBlocks);
    for (const QString &failure : failures)
        emit errorOccurred(failure);

    qint64 samples = 0;
    for (const SampleBlock &block : allBlocks)
        samples += block.samples.size();

    setStatus(QStringLiteral("已加载 %1 个文件 · %2 通道 · %3 采样点")
                  .arg(m_config.files.size())
                  .arg(infos.size())
                  .arg(samples));
    emit loadFinished(infos.size(), samples);
    setRunning(false);
}

} // namespace sw
