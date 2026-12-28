#pragma once

#include "data/IDataSource.h"

class QTimer;

namespace sw {

/**
 * 内置模拟数据源。
 *
 * 用于无网络环境下的功能演示与性能基准：可生成任意通道数（默认 12，
 * 压测时 100~200）的 100Hz 波形，包含背景噪声与一次人工地震事件，
 * 按 1 秒节拍推送，行为与真实实时数据源完全一致。
 */
class DemoSource : public IDataSource
{
    Q_OBJECT
public:
    explicit DemoSource(const SourceConfig &config, QObject *parent = nullptr);

    QString displayName() const override { return m_config.name; }
    SourceKind kind() const override { return SourceKind::Demo; }
    QString endpoint() const override { return QStringLiteral("internal://demo"); }

    void start() override;
    void stop() override;

private:
    void generate(qint64 fromMs, qint64 toMs);
    void emitFrame();

    SourceConfig m_config;
    QTimer *m_timer = nullptr;
    qint64 m_nextMs = 0;
    qint64 m_eventStartMs = 0;
    QVector<TraceId> m_ids;
    int m_rate = 100;
};

} // namespace sw
