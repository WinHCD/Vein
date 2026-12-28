import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: sheet
    property var theme
    property var sources: []

    modal: true
    anchors.centerIn: parent
    // 高度：给足内容高度，屏幕不够时收缩并由内部滚动
    width: Math.min(parent ? parent.width - 24 : 360, 440)
    height: Math.min(parent ? parent.height - 16 : 580, 580)
    padding: 0

    background: Rectangle {
        color: sheet.theme.surface
        radius: 12
        border.color: "#243040"
    }

    onOpened: sources = controller.sources()

    // 状态页打开期间每秒刷新，断网/重连/停滞能即时反映
    Timer {
        interval: 1000
        repeat: true
        running: sheet.opened
        onTriggered: sheet.sources = controller.sources()
    }

    // 内容区可滚动、底部操作行固定，横屏时按钮不会被挤出屏幕
    contentItem: ColumnLayout {
        spacing: 0

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: body.implicitHeight + 24
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: body
                x: 16
                y: 12
                width: flick.width - 32
                spacing: 8

            Text {
                text: "台站信息"
                color: sheet.theme.text
                font.pixelSize: 16
                font.bold: true
            }

            Flickable {
                Layout.fillWidth: true
                Layout.preferredHeight: 190
                clip: true
                contentHeight: stationText.implicitHeight
                Text {
                    id: stationText
                    width: parent.width
                    text: controller.stationInfo
                    color: sheet.theme.text
                    font.pixelSize: 11
                    lineHeight: 1.35
                    wrapMode: Text.WordWrap
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: "#243040"
            }

            Text {
                text: "数据源状态"
                color: sheet.theme.text
                font.pixelSize: 12
                font.bold: true
            }

            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 150
                clip: true
                model: sheet.sources
                spacing: 3
                delegate: ColumnLayout {
                    required property var modelData
                    width: ListView.view.width
                    spacing: 0
                    Text {
                        text: "[" + modelData.kind + "] " + modelData.name
                        color: sheet.theme.text
                        font.pixelSize: 10
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Text {
                        text: modelData.status
                        color: sheet.theme.textDim
                        font.pixelSize: 9
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                }
            }
        }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 16
            spacing: 8
            Button {
                text: "清空数据"
                flat: true
                onClicked: {
                    controller.clearAll()
                    sheet.close()
                }
            }
            Item { Layout.fillWidth: true }
            Button {
                text: "关闭"
                highlighted: true
                onClicked: sheet.close()
            }
        }
    }
}
