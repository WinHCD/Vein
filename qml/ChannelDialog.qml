import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    property var theme
    property var items: []

    modal: true
    anchors.centerIn: parent
    // 高度：给足内容高度，屏幕不够时收缩并由内部滚动
    width: Math.min(parent ? parent.width - 24 : 360, 440)
    height: Math.min(parent ? parent.height - 16 : 640, 640)
    padding: 0

    background: Rectangle {
        color: dialog.theme.surface
        radius: 12
        border.color: "#243040"
    }

    function refresh() {
        items = controller.channelList()
    }

    onOpened: refresh()

    Connections {
        target: controller
        function onStatsChanged() {
            if (dialog.visible)
                dialog.refresh()
        }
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
                x: 14
                y: 12
                width: flick.width - 28
                spacing: 6

            Text {
                text: "通道管理 · " + controller.channelCount + " 个通道"
                color: dialog.theme.text
                font.pixelSize: 15
                font.bold: true
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Button {
                    text: "全部显示"
                    flat: true
                    onClicked: controller.setAllChannelsVisible(true)
                }
                Button {
                    text: "全部隐藏"
                    flat: true
                    onClicked: controller.setAllChannelsVisible(false)
                }
                Button {
                    text: "适配行高"
                    flat: true
                    onClicked: controller.fitRowsToViewport()
                }
                Item { Layout.fillWidth: true }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    text: "自动量程"
                    color: dialog.theme.text
                    font.pixelSize: 12
                }
                Text {
                    Layout.fillWidth: true
                    text: controller.autoScale ? "按可见窗口峰值缩放" : "固定比例，缩放时间轴时波形高度不变"
                    color: dialog.theme.textDim
                    font.pixelSize: 10
                    elide: Text.ElideRight
                }
                Switch {
                    checked: controller.autoScale
                    onToggled: controller.autoScale = checked
                }
            }

            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 260
                clip: true
                model: dialog.items
                spacing: 2

                delegate: RowLayout {
                    required property var modelData
                    width: ListView.view.width
                    spacing: 2

                    CheckBox {
                        checked: modelData.visible
                        onToggled: controller.setChannelVisible(modelData.index, checked)
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Text {
                            text: modelData.label
                            color: dialog.theme.text
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Text {
                            text: modelData.rate + " Hz · " + modelData.samples + " 点"
                            color: dialog.theme.textDim
                            font.pixelSize: 9
                        }
                    }

                    ToolButton {
                        text: "−"
                        onClicked: controller.setChannelGain(modelData.index, Math.max(0.1, modelData.gain / 1.5))
                    }
                    Text {
                        text: Number(modelData.gain).toFixed(2) + "x"
                        color: dialog.theme.textDim
                        font.pixelSize: 10
                        Layout.preferredWidth: 38
                        horizontalAlignment: Text.AlignHCenter
                    }
                    ToolButton {
                        text: "+"
                        onClicked: controller.setChannelGain(modelData.index, Math.min(20.0, modelData.gain * 1.5))
                    }
                }
            }
        }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 14
            Item { Layout.fillWidth: true }
            Button {
                text: "关闭"
                highlighted: true
                onClicked: dialog.close()
            }
        }
    }
}
