import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    property var theme
    property real imeHeight: 0
    property var captureItem
    property bool publicStorage: false

    modal: true
    // 顶部对齐：键盘弹出时只缩短高度，顶部不动，避免弹窗上下跳
    x: (parent ? parent.width - width : 0) / 2
    y: 16
    // 高度：直接给足内容所需高度，屏幕不够时才收缩并滚动（不再用 implicitHeight 估算，避免算小导致截断）
    width: Math.min(parent ? parent.width - 24 : 360, 420)
    height: Math.min(parent ? parent.height - imeHeight - 32 : 460, 460)
    padding: 0

    background: Rectangle {
        color: dialog.theme.surface
        radius: 12
        border.color: "#243040"
    }

    function currentFormat() {
        return formatBox.currentIndex === 0 ? "mseed"
             : formatBox.currentIndex === 1 ? "sac" : "csv"
    }

    function refreshPath() {
        const format = currentFormat()
        let name = controller.suggestedFileName(format)
        pathField.text = controller.defaultExportDir() + "/" + name
        // 让路径从开头显示，否则输入框会滚到末尾，看起来像路径被截断
        pathField.cursorPosition = 0
    }

    function doExport() {
        const message = controller.exportData(currentFormat(), pathField.text, selectionBox.checked)
        controller.notify(message)
        dialog.close()
    }

    function doExportPng() {
        if (!captureItem) {
            controller.notify("当前没有可截图的波形视图")
            return
        }
        let pngPath = pathField.text
        const slash = Math.max(pngPath.lastIndexOf("/"), pngPath.lastIndexOf("\\"))
        pngPath = pngPath.substring(0, slash + 1) + "Vein_" + Date.now() + ".png"
        captureItem.grabToImage(function(result) {
            if (result.saveToFile("file:///" + pngPath)) {
                controller.notify("波形截图已保存 → " + pngPath)
            } else {
                controller.notify("波形截图保存失败")
            }
        })
        dialog.close()
    }

    onOpened: {
        publicStorage = controller.publicStorageGranted()
        refreshPath()
    }

    // 内容区可滚动、底部操作行固定，横屏或按钮栏过高时也能看到「导出」
    contentItem: ColumnLayout {
        spacing: 0

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: Math.max(height, body.implicitHeight + 24)
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: body
                x: 16
                y: 12
                width: flick.width - 32
                spacing: 10

            Text {
                text: "导出数据"
                color: dialog.theme.text
                font.pixelSize: 16
                font.bold: true
            }

            ComboBox {
                id: formatBox
                Layout.fillWidth: true
                model: ["miniSEED (推荐)", "SAC (每通道一个文件)", "CSV (文本)"]
                onActivated: dialog.refreshPath()
            }

            CheckBox {
                id: selectionBox
                text: "仅导出选区"
                enabled: controller.selectionFromMs > 0 && controller.selectionToMs > 0
            }

            TextField {
                id: pathField
                Layout.fillWidth: true
                font.pixelSize: 10
                placeholderText: "导出路径"
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                visible: !dialog.publicStorage
                Text {
                    Layout.fillWidth: true
                    text: "未获得公共目录权限，已自动导出到应用目录（可用 USB/MTP 取走）"
                    color: dialog.theme.textDim
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                }
                Button {
                    text: "授权"
                    flat: true
                    font.pixelSize: 10
                    onClicked: {
                        controller.requestStorageAccess()
                        dialog.publicStorage = controller.publicStorageGranted()
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                text: "miniSEED / SAC 可被 ObsPy、Swarm、GISMO 等标准软件读取；CSV 便于二次分析。"
                color: dialog.theme.textDim
                font.pixelSize: 9
                wrapMode: Text.WordWrap
            }
        }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 16
            spacing: 8
            Button {
                text: "保存截图"
                flat: true
                onClicked: dialog.doExportPng()
            }
            Item { Layout.fillWidth: true }
            Button {
                text: "取消"
                flat: true
                onClicked: dialog.close()
            }
            Button {
                text: "导出"
                highlighted: true
                onClicked: dialog.doExport()
            }
        }
    }
}
