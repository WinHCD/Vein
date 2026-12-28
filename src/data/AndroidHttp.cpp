#include "data/AndroidHttp.h"

#ifdef Q_OS_ANDROID

#include <QJniEnvironment>
#include <QJniObject>

namespace sw {

bool androidHttpGet(const QUrl &url, int timeoutMs, QByteArray &body, QString &error)
{
    body.clear();
    error.clear();

    QJniEnvironment env;

    const QString spec = url.toString(QUrl::FullyEncoded);
    QJniObject jurl = QJniObject::fromString(spec);
    QJniObject urlObject("java/net/URL", "(Ljava/lang/String;)V", jurl.object<jstring>());
    if (env->ExceptionCheck() || !urlObject.isValid()) {
        env->ExceptionClear();
        error = QStringLiteral("URL 构造失败");
        return false;
    }

    QJniObject connection =
        urlObject.callObjectMethod("openConnection", "()Ljava/net/URLConnection;");
    if (env->ExceptionCheck() || !connection.isValid()) {
        env->ExceptionClear();
        error = QStringLiteral("无法建立连接");
        return false;
    }

    connection.callMethod<void>("setConnectTimeout", "(I)V", jint(timeoutMs));
    connection.callMethod<void>("setReadTimeout", "(I)V", jint(timeoutMs));

    QJniObject uaKey = QJniObject::fromString(QStringLiteral("User-Agent"));
    QJniObject uaValue =
        QJniObject::fromString(QStringLiteral("Vein/1.0 (Android)"));
    connection.callMethod<void>("setRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V",
                                uaKey.object<jstring>(), uaValue.object<jstring>());

    const jint status = connection.callMethod<jint>("getResponseCode", "()I");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        error = QStringLiteral("HTTPS 握手或请求失败");
        return false;
    }
    if (status >= 400) {
        error = QStringLiteral("HTTP %1").arg(int(status));
        return false;
    }
    if (status == 204) {
        return true; // 无数据是正常情况
    }

    QJniObject stream =
        connection.callObjectMethod("getInputStream", "()Ljava/io/InputStream;");
    if (env->ExceptionCheck() || !stream.isValid()) {
        env->ExceptionClear();
        error = QStringLiteral("读取响应体失败");
        return false;
    }

    constexpr int kChunk = 16384;
    QByteArray chunk(kChunk, Qt::Uninitialized);
    jbyteArray buffer = env->NewByteArray(kChunk);
    while (true) {
        const jint n = stream.callMethod<jint>("read", "([B)I", buffer);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            error = QStringLiteral("响应读取中断");
            break;
        }
        if (n <= 0)
            break;
        env->GetByteArrayRegion(buffer, 0, n, reinterpret_cast<jbyte *>(chunk.data()));
        body.append(chunk.constData(), int(n));
        if (body.size() > 64 * 1024 * 1024)
            break;
    }
    env->DeleteLocalRef(buffer);

    if (stream.isValid())
        stream.callMethod<void>("close", "()V");
    if (env->ExceptionCheck())
        env->ExceptionClear();
    connection.callMethod<void>("disconnect", "()V");
    if (env->ExceptionCheck())
        env->ExceptionClear();

    return error.isEmpty();
}

} // namespace sw

#else

namespace sw {

bool androidHttpGet(const QUrl &url, int timeoutMs, QByteArray &body, QString &error)
{
    Q_UNUSED(url)
    Q_UNUSED(timeoutMs)
    body.clear();
    error = QStringLiteral("仅 Android 平台可用");
    return false;
}

} // namespace sw

#endif
