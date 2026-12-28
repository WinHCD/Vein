#include "app/AndroidStorage.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace sw {

namespace {

bool dirWritable(const QString &path)
{
    if (path.isEmpty())
        return false;
    QDir dir(path);
    if (dir.exists())
        return QFileInfo(path).isWritable();
    // 目录还不存在时看最近的存在祖先是否可写
    QDir probe(path);
    while (!probe.exists() && probe.cdUp()) {
    }
    return probe.exists() && QFileInfo(probe.absolutePath()).isWritable();
}

QString publicDocumentsDir()
{
#ifdef Q_OS_ANDROID
    // Qt 在 Android 上把 DocumentsLocation 重定向到应用私有目录，
    // 这里必须用系统 API 取真正的公共 Documents
    QJniEnvironment env;
    QJniObject key = QJniObject::fromString(QStringLiteral("Documents"));
    QJniObject dir = QJniObject::callStaticObjectMethod(
        "android/os/Environment", "getExternalStoragePublicDirectory",
        "(Ljava/lang/String;)Ljava/io/File;", key.object<jstring>());
    if (!env->ExceptionCheck() && dir.isValid()) {
        const QString path = dir.callObjectMethod("getAbsolutePath", "()Ljava/lang/String;").toString();
        if (!path.isEmpty())
            return path;
    }
    env->ExceptionClear();
#endif
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString publicDownloadDir()
{
#ifdef Q_OS_ANDROID
    QJniEnvironment env;
    QJniObject key = QJniObject::fromString(QStringLiteral("Download"));
    QJniObject dir = QJniObject::callStaticObjectMethod(
        "android/os/Environment", "getExternalStoragePublicDirectory",
        "(Ljava/lang/String;)Ljava/io/File;", key.object<jstring>());
    if (!env->ExceptionCheck() && dir.isValid()) {
        const QString path = dir.callObjectMethod("getAbsolutePath", "()Ljava/lang/String;").toString();
        if (!path.isEmpty())
            return path;
    }
    env->ExceptionClear();
#endif
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

} // namespace

QString appStorageDir()
{
#ifdef Q_OS_ANDROID
    // 应用专属外部目录 /storage/emulated/0/Android/data/<pkg>/files：
    // 无需任何权限即可读写，且能通过 USB/MTP 或文件管理器取到
    QJniEnvironment env;
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative", "activity",
        "()Landroid/app/Activity;");
    if (context.isValid()) {
        QJniObject ext = context.callObjectMethod(
            "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;",
            static_cast<jstring>(nullptr));
        if (!env->ExceptionCheck() && ext.isValid()) {
            const QString path = ext.callObjectMethod("getAbsolutePath",
                                                      "()Ljava/lang/String;")
                                     .toString();
            if (!path.isEmpty())
                return path;
        }
        env->ExceptionClear();
    }
#endif
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (base.isEmpty())
        base = QDir::homePath();
    return base;
}

bool hasPublicStorageAccess()
{
#ifdef Q_OS_ANDROID
    QJniEnvironment env;
    const jint sdk = QJniObject::getStaticField<jint>("android/os/Build$VERSION", "SDK_INT");
    if (sdk >= 30) {
        // Android 11+：Environment.isExternalStorageManager()
        const jboolean granted = QJniObject::callStaticMethod<jboolean>(
            "android/os/Environment", "isExternalStorageManager", "()Z");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        return granted == JNI_TRUE;
    }
    // Android 10 及以下：应用可写自己的外部目录，公共 Documents 需运行时权限；
    // 这里以实际可写性判断，避免依赖权限回调
    return dirWritable(publicDocumentsDir());
#else
    return true;
#endif
}

bool requestPublicStorageAccess()
{
#ifdef Q_OS_ANDROID
    QJniEnvironment env;
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative", "activity",
        "()Landroid/app/Activity;");
    if (!context.isValid())
        return false;

    const QJniObject pkg = context.callObjectMethod("getPackageName", "()Ljava/lang/String;");

    // Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:<pkg>"))
    QJniObject action = QJniObject::getStaticObjectField(
        "android/provider/Settings", "ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION",
        "Ljava/lang/String;");
    QJniObject packageUri = QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(QStringLiteral("package:%1").arg(pkg.toString()))
            .object<jstring>());
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;Landroid/net/Uri;)V",
                      action.object<jstring>(), packageUri.object<jobject>());
    if (env->ExceptionCheck() || !intent.isValid()) {
        env->ExceptionClear();
        return false;
    }
    intent.callObjectMethod("addFlags", "(I)Landroid/content/Intent;", jint(0x10000000));
    context.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object<jobject>());
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    return true;
#else
    return false;
#endif
}

QString writableWorkDir()
{
    const QString documents = publicDocumentsDir();
    if (hasPublicStorageAccess() && !documents.isEmpty() && dirWritable(documents))
        return QDir(documents).filePath(QStringLiteral("Vein"));
    return QDir(appStorageDir()).filePath(QStringLiteral("Vein"));
}

QStringList publicWaveDirs()
{
    QStringList dirs;
    const QString documents = publicDocumentsDir();
    const QString downloads = publicDownloadDir();
    if (!documents.isEmpty()) {
        dirs << documents << QDir(documents).filePath(QStringLiteral("Vein"))
             << QDir(documents).filePath(QStringLiteral("SeisWave"));
    }
    if (!downloads.isEmpty())
        dirs << downloads;
    dirs.removeDuplicates();
    return dirs;
}

} // namespace sw
