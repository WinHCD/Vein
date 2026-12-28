#include "data/IDataSource.h"

namespace sw {

IDataSource::IDataSource(QObject *parent)
    : QObject(parent)
{
}

void IDataSource::setStatus(const QString &text)
{
    if (m_status == text)
        return;
    m_status = text;
    emit statusChanged(m_status);
}

void IDataSource::setRunning(bool running)
{
    m_running = running;
}

} // namespace sw
