#pragma once

#include "data/HttpWaveSource.h"

namespace sw {

/// FDSN Web Service（dataselect + station）数据源
class FdsnWsSource : public HttpWaveSource
{
    Q_OBJECT
public:
    explicit FdsnWsSource(const SourceConfig &config, QObject *parent = nullptr);

    SourceKind kind() const override { return SourceKind::FdsnWs; }

protected:
    QUrl buildDataUrl(const SourceConfig &config, qint64 startMs, qint64 endMs) const override;
    QUrl buildStationUrl(const SourceConfig &config) const override;
    QString processPayload(const QByteArray &payload) override;

private:
    QUrl serviceUrl(const SourceConfig &config, const QString &service) const;
};

} // namespace sw
