#pragma once

#include "data/HttpWaveSource.h"

namespace sw {

/**
 * IRIS WWS（Web Wave Server）数据源。
 *
 * WWS 的 /ws/query?req=wavepanel 在 format=miniseed 时返回 miniSEED，
 * 在 ascii 模式下返回"头行 + 采样值"的文本流。本实现两种响应均支持，
 * 因此也可以对接任何兼容 WWS 的自建波形服务。
 */
class WwsSource : public HttpWaveSource
{
    Q_OBJECT
public:
    explicit WwsSource(const SourceConfig &config, QObject *parent = nullptr);

    SourceKind kind() const override { return SourceKind::Wws; }

protected:
    QUrl buildDataUrl(const SourceConfig &config, qint64 startMs, qint64 endMs) const override;
    QString processPayload(const QByteArray &payload) override;

private:
    QString parseTextPayload(const QByteArray &payload);
};

} // namespace sw
