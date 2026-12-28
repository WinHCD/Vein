#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

namespace sw {

/**
 * Android 专用 HTTP(S) 取数。
 *
 * Qt 6.8.3 的 Android 预编译包只带 qopensslbackend 插件、不带 libssl/libcrypto，
 * 运行时 QSslSocket::supportsSsl() 为 false，https 请求会直接失败
 * （"TLS initialization failed"）。这里改用 Android 系统自带的 HTTPS 栈
 * （java.net.HttpURLConnection）取数，绕开对 OpenSSL 的依赖。
 *
 * 非 Android 平台恒返回 false，调用方走 QNetworkAccessManager 原路径。
 */
bool androidHttpGet(const QUrl &url, int timeoutMs, QByteArray &body, QString &error);

} // namespace sw
