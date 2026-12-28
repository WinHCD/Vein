# 地脉 Vein · 地震波形查看器

一个能在手机和电脑上看地震波形的小项目（还在慢慢加功能）。代码和文档由 AI 助手（TRAE）按需求生成，人工负责提需求、试用和反馈。

- 名称：中文名 **地脉**，英文名 **Vein**（中文系统显示「地脉」，其它语言显示「Vein」）
- 应用名 / 包名：`Vein`　`org.vein.viewer`
- 技术栈：Qt 6.8.3（Core / Gui / Network / Qml / Quick / QuickControls2）、C++17、QML、OpenGL ES
- 安装包：到 Releases 下载（安卓 arm64）

## 功能特性

**数据接入**

- 能连 FDSNWS、WWS、SeedLink、EWS，也能打开本机的 miniSEED / SEED / SAC 文件；另外带一个模拟源，没网时也能看看样子
- 同一台服务器看多个台站不会重复握手；SeedLink 断线重连会把断开那段数据补回来
- 手机放后台被系统冻结，切回来自动重连
- 台站信息能看到经纬度、灵敏度、传感器类型（服务器提供了才有）

**显示与交互**

- 波形用显卡画，上百个通道缩放平移也不卡
- 一页显示几分钟、几个通道自己定，默认 5 分钟 / 5 通道
- 「跟随」时波形跟着真实时间往前走
- 自动量程会把波形摆正，并标出上边界、中线、下边界的数值
- 单指拖平移、双指捏合缩放、点一下定游标、拖一段做选区
- 通道可以单独隐藏、调增益

**导出**

- miniSEED（最通用）、SAC（每通道一个文件）、CSV、截图 PNG
- 可以只导出选区；没给存储权限时自动存到应用目录，不会失败

## 界面截图

| 分页波形 | 选区与游标 |
|---|---|
| ![分页波形](deliverables/screenshots/android-fit-5rows-full.png) | ![选区](deliverables/screenshots/android-selection.png) |

| SeedLink 实时 | 台站元数据 |
|---|---|
| ![SeedLink](deliverables/screenshots/android-seedlink.png) | ![台站信息](deliverables/screenshots/android-station-meta-fdsn.png) |

| 每页时间/通道设置 | 导出 |
|---|---|
| ![适配页面](deliverables/screenshots/android-fit-dialog-input-only.png) | ![导出](deliverables/screenshots/android-export-public-documents.png) |

## 构建

### 依赖

| 组件 | 版本 |
|---|---|
| Qt | 6.8.3（桌面 mingw_64 / Android arm64_v8a） |
| CMake | 3.21+，生成器 Ninja |
| C++ | C++17 |
| Android（可选） | SDK 34、NDK 26.1.10909125、JDK 17 |

### 桌面

```bash
cmake -S . -B build/desktop -G Ninja \
      -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/mingw_64 \
      -DCMAKE_BUILD_TYPE=Release
cmake --build build/desktop -j 8
```

运行 `build/desktop/Vein`（Windows 为 `Vein.exe`）；`ctest --test-dir build/desktop` 跑解析/数据模型/协议/性能测试。

### Android

```bash
/path/to/Qt/6.8.3/android_arm64_v8a/bin/qt-cmake -S . -B build/android -G Ninja \
      -DANDROID_SDK_ROOT=/path/to/Android/SDK \
      -DANDROID_NDK_ROOT=/path/to/Android/SDK/ndk/26.1.10909125
cmake --build build/android -j 8
cd build/android/android-build && ./gradlew assembleDebug
```

产物：`build/android/android-build/build/outputs/apk/debug/android-build-debug.apk`，debug 包用调试密钥自动签名，可直接安装。

release 包默认不签名，**装不上**（`INSTALL_PARSE_FAILED_NO_CERTIFICATES`）。用 Qt Creator 构建时在 Projects → Build → Application Signature 里填自己的 keystore 和别名（勾上 Sign package），才会产出已签名包。

## 目录结构

```
.
├── CMakeLists.txt          # 构建入口：核心库 + 应用外壳 + QML 模块
├── android/                # AndroidManifest 等打包模板
├── qml/                    # 界面：主窗口与各类弹窗
│   ├── Main.qml            # 波形区、工具栏、手势
│   ├── SourceDialog.qml    # 添加数据源（在线/本地文件）
│   ├── FitDialog.qml       # 一页时间宽度与通道数
│   ├── ChannelDialog.qml   # 通道显隐与增益
│   ├── ExportDialog.qml    # 导出 miniSEED / SAC / CSV / PNG
│   └── InfoSheet.qml       # 网络状态与数据源列表
├── src/
│   ├── core/               # 类型、时间工具、样本缓冲、波形数据模型
│   ├── data/               # FDSNWS / WWS / SeedLink / EWS / 本地文件 / 模拟源
│   ├── format/             # miniSEED / SEED / SAC 解析（含 Steim 1/2 解压）
│   ├── render/             # WaveformItem：场景图渲染
│   ├── storage/            # 导出服务
│   └── app/                # AppController（QML 门面）、SourceManager、Android 存储
├── tests/                  # 单元与性能测试
├── docs/                   # 使用说明
└── deliverables/           # 界面截图
```

## 使用说明

怎么连数据源、各个按钮干嘛、怎么导出、常见问题，都写在 [使用说明](docs/使用说明.md) 里。

## 许可证

本项目代码采用 [MIT 许可证](LICENSE)。

安装包里打包了 Qt 6.8.3（Core / Gui / Network / Qml / Quick / QuickControls2），这些库以 [LGPLv3](https://www.gnu.org/licenses/lgpl-3.0.html) 方式使用：APK 内为动态库（`libQt6*.so`），可按 LGPL 要求自行替换；Qt 源码可从 <https://download.qt.io/official_releases/qt/6.8/> 获取。
