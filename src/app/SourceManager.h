#pragma once

#include "core/Types.h"

#include <QObject>
#include <QVector>

class QThread;

namespace sw {

class IDataSource;
class WaveformModel;

/**
 * 数据源生命周期管理：为每个数据源创建独立工作线程，
 * 将 blocksReady / channelsReady 聚合写入 WaveformModel。
 *
 * 数据接入层与 UI 之间只有本类一条通道，新增数据源只需在 createSource()
 * 中注册，即可被全部界面与导出功能复用。
 */
class SourceManager : public QObject
{
    Q_OBJECT
public:
    explicit SourceManager(WaveformModel *model, QObject *parent = nullptr);
    ~SourceManager() override;

    int count() const { return m_entries.size(); }
    QString nameAt(int index) const;
    QString statusAt(int index) const;
    QString kindAt(int index) const;

    bool addSource(const SourceConfig &config);
    /// 若已存在相同服务器的连接，则在其上追加订阅，避免为每个台站新建连接
    bool reuseConnection(const SourceConfig &config);
    void stopSource(int index);
    void stopAll();
    /// 停止并移除全部数据源，之后新增的数据源不会复用已停止的连接
    void removeAll();

signals:
    void sourcesChanged();
    void sourceStatusChanged(int index, const QString &status);
    void errorRaised(const QString &message);

private:
    struct Entry
    {
        SourceConfig config;
        IDataSource *source = nullptr;
        QThread *thread = nullptr;
        QString status;
    };

    static IDataSource *createSource(const SourceConfig &config);
    void handleBlocks(const QVector<SampleBlock> &blocks);
    void handleChannels(const QVector<ChannelInfo> &channels);

    WaveformModel *m_model = nullptr;
    QVector<Entry> m_entries;
};

} // namespace sw
