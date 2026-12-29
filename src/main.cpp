#include "app/AppController.h"
#include "core/WaveformModel.h"
#include "render/WaveformItem.h"

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QtQml/qqml.h>

#include <cstdio>
#include <cstdlib>

namespace {

/// QML/运行时警告落盘，便于移动端无控制台环境下排查问题
void installMessageHandler()
{
    static QFile logFile;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    logFile.setFileName(dir + QStringLiteral("/seiswave.log"));
    logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);

    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &, const QString &msg) {
        const char *level = "INFO";
        if (type == QtWarningMsg)
            level = "WARN";
        else if (type == QtCriticalMsg)
            level = "CRIT";
        else if (type == QtFatalMsg)
            level = "FATAL";
        const QByteArray line = QStringLiteral("[%1] %2 %3\n")
                                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")),
                                         QString::fromLatin1(level), msg)
                                    .toUtf8();
        if (logFile.isOpen()) {
            logFile.write(line);
            logFile.flush();
        }
        std::fputs(line.constData(), stderr);
    });
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Vein"));
    QCoreApplication::setApplicationName(QStringLiteral("Vein"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("地脉 Vein"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.0.0"));

    QQuickStyle::setStyle(QStringLiteral("Material"));
    // 桌面端窗口/任务栏图标（exe 文件图标由 resources/win/vein.rc 嵌入）
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/app.png")));
    installMessageHandler();

    qmlRegisterType<sw::WaveformItem>("Vein.Core", 1, 0, "WaveformItem");
    qmlRegisterUncreatableType<sw::WaveformModel>("Vein.Core", 1, 0, "WaveformModel",
                                                  QStringLiteral("由 AppController 统一持有"));

    sw::AppController controller;

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("controller"), &controller);

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        []() { QCoreApplication::exit(-1); }, Qt::QueuedConnection);

    engine.load(QUrl(QStringLiteral("qrc:/Vein/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return -1;

    const int exitCode = app.exec();
#ifdef Q_OS_ANDROID
    // Qt 6.8 在 Android 上退出时会崩在渲染线程收尾阶段：
    // FORTIFY: pthread_mutex_lock called on a destroyed mutex -> SIGABRT，
    // 属于 Qt 场景图 / QtActivity 的拆除顺序问题（渲染线程还没停，对象已经析构）。
    // 应用状态都已在改动时写入 QSettings 与文件，这里直接结束进程，
    // 跳过这条会崩溃的析构链；桌面端仍走正常析构。
    std::_Exit(exitCode);
#endif
    return exitCode;
}
