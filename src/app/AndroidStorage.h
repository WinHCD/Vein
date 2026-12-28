#pragma once

#include <QString>
#include <QStringList>

namespace sw {

/// 是否已获得公共目录（Documents/Download）读写权限。
/// Android 11+ 需要「所有文件访问」特殊权限；桌面恒为 true。
bool hasPublicStorageAccess();

/// 弹系统设置页让用户授予「所有文件访问」（Android 11+）。
/// 返回是否已发起跳转；桌面返回 false。
bool requestPublicStorageAccess();

/// 应用专属外部目录（无需任何权限即可读写）。
QString appStorageDir();

/// 当前可用的波形文件目录（公共 Documents 有权限时优先，否则用应用目录）。
QString writableWorkDir();

/// 公共波形目录真实路径（Documents、Download）；无权限时列表为空即可
QStringList publicWaveDirs();

} // namespace sw
