import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Window
import Vein.Core 1.0

ApplicationWindow {
    id: root
    visible: true
    width: 420
    height: 860
    minimumWidth: 320
    minimumHeight: 480
    title: qsTr("地震波形查看器")
    color: theme.background

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.background: theme.surface
    Material.foreground: theme.text

    Theme { id: theme }
    property bool selectMode: false
    property var tickList: []

    // 只要有弹窗（数据源 / 适配 / 导出 / 通道 / 状态）开着，就冻结视口高度。
    // 键盘弹出时 Android 先改窗口高度、稍后才把 inputMethod.visible 置真，
    // 只看 visible 会漏掉第一帧，波形行会先动一下再回来（画面"漂移"）。
    // 键盘占用的高度（逻辑像素）。manifest 用 adjustNothing，窗口不再被系统改尺寸，
    // 由弹窗自己让出键盘区域——否则窗口一缩，整个应用画面会跟着上下跳
    readonly property real keyboardHeight: {
        if (!Qt.inputMethod.visible)
            return 0
        const h = Qt.inputMethod.keyboardRectangle.height
        return h > height * 1.2 ? h / Screen.devicePixelRatio : h
    }

    readonly property bool dialogOpen: sourceDialog.opened || channelDialog.opened
                                       || exportDialog.opened || fitDialog.opened
                                       || infoSheet.opened

    function refreshTicks() {
        tickList = wave.timeTicks()
    }

    Timer {
        interval: 200
        running: true
        repeat: true
        onTriggered: root.refreshTicks()
    }

    Connections {
        target: controller
        function onToast(message) { toast.show(message) }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ------------------------------------------------------------------
        // 顶部信息栏
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 54
            color: theme.surface

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 6
                spacing: 8

                Rectangle {
                    width: 9
                    height: 9
                    radius: 5
                    color: controller.followLive ? theme.accent : theme.textDim
                }

                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Text {
                        text: "Vein"
                        color: theme.text
                        font.pixelSize: 15
                        font.bold: true
                    }
                    Text {
                        text: controller.windowLabel
                        color: theme.textDim
                        font.pixelSize: 10
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                }

                Text {
                    text: controller.channelCount + " 通道"
                    color: theme.textDim
                    font.pixelSize: 10
                }

                ToolButton {
                    text: controller.followLive ? "跟随中" : "跟随"
                    font.pixelSize: 11
                    onClicked: controller.followLive = !controller.followLive
                }
                ToolButton {
                    text: "ⓘ"
                    font.pixelSize: 15
                    onClicked: infoSheet.open()
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: "#1E2836"
            }
        }

        // ------------------------------------------------------------------
        // 时间刻度
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 20
            color: theme.surfaceAlt

            TimeRuler {
                anchors.fill: parent
                anchors.leftMargin: 0
                theme: theme
                ticks: root.tickList
            }
        }

        // ------------------------------------------------------------------
        // 波形显示区
        // ------------------------------------------------------------------
        Item {
            id: waveArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            WaveformItem {
                id: wave
                anchors.fill: parent
                model: controller.model
                viewStartMs: controller.viewStartMs
                viewEndMs: controller.viewEndMs
                rowHeight: controller.rowHeight
                scrollOffset: controller.scrollOffset
                cursorTimeMs: controller.cursorTimeMs
                selectedChannel: controller.selectedChannel
                selectionFromMs: controller.selectionFromMs
                selectionToMs: controller.selectionToMs
                waveColor: theme.wave
                gridColor: theme.grid
                autoScale: controller.autoScale
                cursorColor: theme.cursor
                // 选区底色要半透明，否则整块盖住波形；标签/边框仍用不透明的 theme.selection
                selectionColor: Qt.rgba(theme.selection.r, theme.selection.g,
                                        theme.selection.b, 0.22)
                onWidthChanged: controller.viewportWidth = width
                // 弹窗打开期间窗口高度会被键盘改小，此时不重算行高，
                // 否则波形行会先整体移动、键盘收起后又弹回来（画面"漂移"）
                onHeightChanged: {
                    if (!root.dialogOpen)
                        controller.viewportHeight = height
                }
            }

            ChannelOverlay {
                anchors.fill: parent
                theme: theme
                rows: controller.channelRows
                scaleLabels: wave.scaleLabels
            }

            // 弹窗全部关闭后补一次同步：此时键盘已收起、窗口高度才是最终值
            Connections {
                target: root
                function onDialogOpenChanged() {
                    if (!root.dialogOpen)
                        viewportSync.restart()
                }
            }
            Timer {
                id: viewportSync
                interval: 120
                onTriggered: controller.viewportHeight = waveArea.height
            }

            // 空数据提示
            Column {
                anchors.centerIn: parent
                spacing: 6
                visible: controller.channelCount === 0
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "暂无波形数据"
                    color: theme.textDim
                    font.pixelSize: 13
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "点击下方「数据源」接入 FDSNWS / SeedLink 或加载本地文件"
                    color: theme.textDim
                    font.pixelSize: 10
                }
            }

            // 选区提示
            Rectangle {
                visible: controller.selectionFromMs > 0 && controller.selectionToMs > 0
                anchors.top: parent.top
                anchors.topMargin: 4
                anchors.horizontalCenter: parent.horizontalCenter
                width: selectionLabel.implicitWidth + 14
                height: 20
                radius: 4
                color: "#CC14202C"
                border.color: theme.selection
                Text {
                    id: selectionLabel
                    anchors.centerIn: parent
                    color: theme.text
                    font.pixelSize: 9
                    text: "选区 " + (Math.abs(controller.selectionToMs - controller.selectionFromMs) / 1000).toFixed(1) + " 秒"
                }
            }

            MouseArea {
                id: gestureArea
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                property real lastX: 0
                property real lastY: 0
                property bool dragging: false
                property real pressRatio: 0

                onPressed: function(mouse) {
                    lastX = mouse.x
                    lastY = mouse.y
                    dragging = false
                    pressRatio = mouse.x / Math.max(1, width)
                    // 画选区时先冻结时间窗，否则跟随实时会让选区跟着跑、拖不准
                    if (root.selectMode && controller.followLive)
                        controller.followLive = false
                }
                onPositionChanged: function(mouse) {
                    const dx = mouse.x - lastX
                    const dy = mouse.y - lastY
                    if (Math.abs(dx) + Math.abs(dy) > 3)
                        dragging = true
                    if (root.selectMode) {
                        controller.setSelectionRatio(pressRatio, mouse.x / Math.max(1, width))
                    } else if (dragging) {
                        if (Math.abs(dx) >= Math.abs(dy))
                            controller.panRatio(dx / Math.max(1, width))
                        else
                            controller.scrollChannels(dy)
                    }
                    lastX = mouse.x
                    lastY = mouse.y
                }
                onReleased: function(mouse) {
                    if (!dragging) {
                        controller.setCursorRatio(mouse.x / Math.max(1, width))
                        controller.selectChannelAtY(mouse.y)
                    }
                }
                onDoubleClicked: controller.fitAll()
            }

            PinchHandler {
                id: pinch
                property real baseSpan: 0
                // 关键：PinchHandler 默认把父项作为变换目标，会自动改 waveArea 的
                // scale / rotation，导致整块波形连同标注一起被旋转缩放。
                // 置空后只用捏合数值驱动时间轴缩放。
                target: null
                onActiveChanged: {
                    if (active) {
                        baseSpan = controller.viewEndMs - controller.viewStartMs
                        // 兼容旧版本可能残留的变换
                        waveArea.scale = 1
                        waveArea.rotation = 0
                    }
                }
                onScaleChanged: {
                    if (!active || baseSpan <= 0)
                        return
                    const targetSpan = baseSpan / Math.max(0.05, pinch.scale)
                    const current = controller.viewEndMs - controller.viewStartMs
                    if (current > 0)
                        controller.zoomBy(current / targetSpan,
                                          pinch.centroid.position.x / Math.max(1, waveArea.width))
                }
            }

            WheelHandler {
                onWheel: function(event) {
                    controller.zoomBy(event.angleDelta.y > 0 ? 1.2 : 1 / 1.2,
                                      event.x / Math.max(1, waveArea.width))
                    event.accepted = true
                }
            }
        }

        // ------------------------------------------------------------------
        // 状态条
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: theme.surfaceAlt

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: controller.cursorLabel
                    color: theme.textDim
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                Text {
                    text: controller.statsText
                    color: theme.textDim
                    font.pixelSize: 9
                }
                Text {
                    text: wave.rebuildCostMs.toFixed(1) + "ms"
                    color: wave.rebuildCostMs > 20 ? theme.danger : theme.accent
                    font.pixelSize: 9
                }
            }
        }

        // ------------------------------------------------------------------
        // 底部工具栏
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 58
            color: theme.surface

            Rectangle {
                anchors.top: parent.top
                width: parent.width
                height: 1
                color: "#1E2836"
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                spacing: 0

                Repeater {
                    model: [
                        { "label": "数据源", "action": "source" },
                        { "label": "通道",   "action": "channel" },
                        { "label": "缩小",   "action": "zoomOut" },
                        { "label": "放大",   "action": "zoomIn" },
                        { "label": "选区",   "action": "select" },
                        { "label": "导出",   "action": "export" },
                        { "label": "适配",   "action": "fit" }
                    ]

                    delegate: Item {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        Column {
                            anchors.centerIn: parent
                            spacing: 1
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 30
                                height: 26
                                radius: 6
                                color: (modelData.action === "select" && root.selectMode)
                                       ? theme.accent : "#1B2533"

                                // 用矢量绘制图标，避免 Android 字体缺少 Unicode 字形
                                Canvas {
                                    id: iconCanvas
                                    anchors.centerIn: parent
                                    width: 18
                                    height: 18
                                    onPaint: {
                                        const ctx = getContext("2d")
                                        ctx.reset()
                                        ctx.strokeStyle = theme.text
                                        ctx.lineWidth = 1.5
                                        ctx.lineCap = "round"
                                        ctx.lineJoin = "round"
                                        switch (modelData.action) {
                                        case "source":      // 数据源：三层横线
                                            ctx.beginPath()
                                            ctx.moveTo(3, 5); ctx.lineTo(15, 5)
                                            ctx.moveTo(3, 9); ctx.lineTo(15, 9)
                                            ctx.moveTo(3, 13); ctx.lineTo(15, 13)
                                            ctx.stroke()
                                            break
                                        case "channel":     // 通道：波形折线
                                            ctx.beginPath()
                                            ctx.moveTo(1, 9); ctx.lineTo(4, 9)
                                            ctx.lineTo(6, 3); ctx.lineTo(9, 15)
                                            ctx.lineTo(11, 9); ctx.lineTo(17, 9)
                                            ctx.stroke()
                                            break
                                        case "zoomOut":
                                            ctx.beginPath()
                                            ctx.moveTo(3, 9); ctx.lineTo(15, 9)
                                            ctx.stroke()
                                            break
                                        case "zoomIn":
                                            ctx.beginPath()
                                            ctx.moveTo(3, 9); ctx.lineTo(15, 9)
                                            ctx.moveTo(9, 3); ctx.lineTo(9, 15)
                                            ctx.stroke()
                                            break
                                        case "select":      // 选区：虚线框
                                            ctx.setLineDash([3, 2])
                                            ctx.strokeRect(3, 3, 12, 12)
                                            ctx.setLineDash([])
                                            break
                                        case "export":      // 导出：向下箭头
                                            ctx.beginPath()
                                            ctx.moveTo(9, 2); ctx.lineTo(9, 12)
                                            ctx.moveTo(4, 8); ctx.lineTo(9, 13); ctx.lineTo(14, 8)
                                            ctx.moveTo(3, 16); ctx.lineTo(15, 16)
                                            ctx.stroke()
                                            break
                                        default:            // 适配：四角外扩
                                            ctx.beginPath()
                                            ctx.moveTo(3, 7); ctx.lineTo(3, 3); ctx.lineTo(7, 3)
                                            ctx.moveTo(11, 3); ctx.lineTo(15, 3); ctx.lineTo(15, 7)
                                            ctx.moveTo(15, 11); ctx.lineTo(15, 15); ctx.lineTo(11, 15)
                                            ctx.moveTo(7, 15); ctx.lineTo(3, 15); ctx.lineTo(3, 11)
                                            ctx.stroke()
                                            break
                                        }
                                    }
                                }
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: modelData.label
                                color: theme.textDim
                                font.pixelSize: 9
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                switch (modelData.action) {
                                case "source": sourceDialog.open(); break
                                case "channel": channelDialog.open(); break
                                case "zoomOut": controller.zoomBy(0.6, 1.0); break
                                case "zoomIn": controller.zoomBy(1.7, 1.0); break
                                case "select": root.selectMode = !root.selectMode; break
                                case "export": exportDialog.open(); break
                                case "fit":
                                    fitDialog.open()
                                    break
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    SourceDialog { id: sourceDialog; theme: theme; imeHeight: root.keyboardHeight }
    ChannelDialog { id: channelDialog; theme: theme }
    ExportDialog { id: exportDialog; theme: theme; captureItem: wave; imeHeight: root.keyboardHeight }
    FitDialog { id: fitDialog; theme: theme; imeHeight: root.keyboardHeight }
    InfoSheet { id: infoSheet; theme: theme }
    Toast { id: toast; theme: theme }

    Component.onCompleted: {
        controller.setWindowSeconds(300)
    }
}
