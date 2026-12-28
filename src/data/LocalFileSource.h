#pragma once

#include "data/IDataSource.h"

#include <QStringList>

namespace sw {

/// 本地波形文件数据源：支持 SEED / miniSEED / SAC
class LocalFileSource : public IDataSource
{
    Q_OBJECT
public:
    explicit LocalFileSource(const SourceConfig &config, QObject *parent = nullptr);

    QString displayName() const override { return m_config.name; }
    SourceKind kind() const override { return SourceKind::LocalFile; }
    QString endpoint() const override { return m_config.files.join(QStringLiteral("; ")); }

    void start() override;
    void stop() override { setRunning(false); }

signals:
    void loadFinished(int channels, qint64 samples);

private:
    SourceConfig m_config;
};

} // namespace sw
