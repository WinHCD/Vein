cmake_minimum_required(VERSION 3.21)

project(Vein VERSION 1.0.1 LANGUAGES CXX)

if(WIN32)
    enable_language(RC)   # Windows 资源（exe 图标）编译
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2)

qt_standard_project_setup()

# ---------------------------------------------------------------------------
# 平台无关核心库：数据接入层 / 格式解析层 / 波形数据层 / 存储导出层
# 该库不包含任何 QML 或平台相关代码，可直接被桌面端、iOS、嵌入式端复用
# ---------------------------------------------------------------------------
add_library(vein_core STATIC
    src/core/Types.h
    src/core/TimeUtil.h
    src/core/TimeUtil.cpp
    src/core/SampleBuffer.h
    src/core/SampleBuffer.cpp
    src/core/WaveformModel.h
    src/core/WaveformModel.cpp

    src/format/MiniSeed.h
    src/format/MiniSeed.cpp
    src/format/Steim.h
    src/format/Steim.cpp
    src/format/Sac.h
    src/format/Sac.cpp
    src/format/SeedVolume.h
    src/format/SeedVolume.cpp
    src/format/WaveformReader.h
    src/format/WaveformReader.cpp

    src/data/IDataSource.h
    src/data/IDataSource.cpp
    src/data/HttpWaveSource.h
    src/data/HttpWaveSource.cpp
    src/data/AndroidHttp.h
    src/data/AndroidHttp.cpp
    src/data/FdsnWsSource.h
    src/data/FdsnWsSource.cpp
    src/data/WwsSource.h
    src/data/WwsSource.cpp
    src/data/SeedLinkSource.h
    src/data/SeedLinkSource.cpp
    src/data/EwsSource.h
    src/data/EwsSource.cpp
    src/data/LocalFileSource.h
    src/data/LocalFileSource.cpp
    src/data/DemoSource.h
    src/data/DemoSource.cpp

    src/storage/ExportService.h
    src/storage/ExportService.cpp
)

target_include_directories(vein_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(vein_core PUBLIC Qt6::Core Qt6::Gui Qt6::Network)

if(MSVC)
    target_compile_options(vein_core PRIVATE /utf-8)
endif()

# ---------------------------------------------------------------------------
# 应用外壳：渲染层 + 交互控制层 + QML 界面
# ---------------------------------------------------------------------------
qt_add_executable(Vein
    src/main.cpp
    src/app/AppController.h
    src/app/AppController.cpp
    src/app/AndroidStorage.h
    src/app/AndroidStorage.cpp
    src/app/SourceManager.h
    src/app/SourceManager.cpp
    src/render/WaveformItem.h
    src/render/WaveformItem.cpp
)

# 目标名、可执行文件名与 QML 模块 URI 统一为 Vein
qt_add_qml_module(Vein
    URI Vein
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/Theme.qml
        qml/TimeRuler.qml
        qml/ChannelOverlay.qml
        qml/SourceDialog.qml
        qml/ChannelDialog.qml
        qml/ExportDialog.qml
        qml/FitDialog.qml
        qml/InfoSheet.qml
        qml/Toast.qml
)

target_link_libraries(Vein PRIVATE
    vein_core
    Qt6::Quick
    Qt6::QuickControls2
)

# ---------------------------------------------------------------------------
# 应用图标
#  - resources/icons/app.png：运行时窗口 / 任务栏图标（:/icons/app.png）
#  - resources/win/vein.rc：Windows 可执行文件图标（嵌入 exe）
# ---------------------------------------------------------------------------
qt_add_resources(Vein "app_icons"
    PREFIX "/icons"
    BASE resources/icons
    FILES resources/icons/app.png
)

if(WIN32)
    target_sources(Vein PRIVATE resources/win/vein.rc)
    # rc 中按相对名引用 app.ico，windres 需能从包含路径找到它
    target_include_directories(Vein PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/resources/win)
endif()

set_target_properties(Vein PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
    QT_ANDROID_PACKAGE_NAME "org.vein.viewer"
    QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
    QT_ANDROID_VERSION_CODE 2
    QT_ANDROID_MIN_SDK_VERSION 26
    QT_ANDROID_TARGET_SDK_VERSION 34
)

if(ANDROID)
    # Android 15+ 的 16 KB 页设备要求 ELF 段按 16 KB 对齐
    target_link_options(Vein PRIVATE "-Wl,-z,max-page-size=16384")
endif()

include(GNUInstallDirs)
install(TARGETS Vein
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

option(VEIN_BUILD_TESTS "Build Vein unit / functional tests" ON)
if(VEIN_BUILD_TESTS AND NOT ANDROID
   AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    enable_testing()
    add_subdirectory(tests)
endif()
