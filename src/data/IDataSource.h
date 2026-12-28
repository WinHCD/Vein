#pragma once

#include "core/Types.h"

#include <QObject>
#include <QString>

namespace sw {

/**
 * 数据源标准扩展接口。
 *
 * 所有接入方式（FDSNWS / WWS / SeedLink / Earthworm / 本地文件 / 模拟源）
 * 均实现该接口，运行在各自的工作线程中。上层只依赖本接口与信号，
 * 新增数据源只需派生一个新类并注册到 SourceManager，不触及渲染与 UI。
 */
class IDataSource : public QObject
{
    Q_OBJECT
public:
    explicit IDataSource(QObject *parent = nullptr);
    ~IDataSource() override = default;

    virtual QString displayName() const = 0;
    virtual SourceKind kind() const = 0;
    virtual QString endpoint() const { return QString(); }

    /// 在所属工作线程内启动
    virtual void start() = 0;
    /// 在所属工作线程内停止
    virtual void stop() = 0;

    QString statusText() const { return m_status; }
    bool isRunning() const { return m_running; }

signals:
    void blocksReady(const QVector<sw::SampleBlock> &blocks);
    void channelsReady(const QVector<sw::ChannelInfo> &channels);
    void statusChanged(const QString &text);
    void errorOccurred(const QString &message);

protected:
    void setStatus(const QString &text);
    void setRunning(bool running);

private:
    QString m_status;
    bool m_running = false;
};

} // namespace sw
