import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    property var theme
    property real imeHeight: 0

    modal: true
    // 顶部对齐：键盘弹出时只缩短高度，顶部不动，避免弹窗上下跳
    x: (parent ? parent.width - width : 0) / 2
    y: 16
    width: Math.min(parent ? parent.width - 24 : 320, 340)
    height: Math.min(parent ? parent.height - imeHeight - 32 : 268, 268)
    padding: 0

    background: Rectangle {
        color: dialog.theme.surface
        radius: 12
        border.color: "#243040"
    }

    function apply() {
        const minutes = Math.max(0.1, Math.min(10080, parseFloat(spanField.text) || 5))
        const channels = Math.max(1, Math.min(200, parseInt(channelField.text) || 5))
        controller.clearSelection()
        controller.applyFit(minutes * 60, channels)
        dialog.close()
    }

    onOpened: {
        spanField.text = String(Math.round(controller.fitSpanSeconds() / 60 * 10) / 10)
        channelField.text = String(controller.fitChannelsPerPage())
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        Text {
            text: "适配页面"
            color: dialog.theme.text
            font.pixelSize: 16
            font.bold: true
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: "时间宽度（分钟）"; color: dialog.theme.textDim; font.pixelSize: 11; Layout.fillWidth: true }
            TextField {
                id: spanField
                Layout.preferredWidth: 96
                text: "5"
                font.pixelSize: 12
                horizontalAlignment: TextInput.AlignHCenter
                validator: DoubleValidator { bottom: 0.1; top: 10080; decimals: 1 }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: "每页通道数（个）"; color: dialog.theme.textDim; font.pixelSize: 11; Layout.fillWidth: true }
            TextField {
                id: channelField
                Layout.preferredWidth: 96
                text: "5"
                font.pixelSize: 12
                horizontalAlignment: TextInput.AlignHCenter
                validator: IntValidator { bottom: 1; top: 200 }
            }
        }

        Text {
            Layout.fillWidth: true
            text: "共 " + controller.channelCount + " 个通道，约 "
                  + Math.max(1, Math.ceil(controller.channelCount
                                          / Math.max(1, parseInt(channelField.text) || 5))) + " 页；超出一页可滑动查看"
            color: dialog.theme.textDim
            font.pixelSize: 9
            wrapMode: Text.WordWrap
        }

        Item { Layout.fillHeight: true }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                text: "全部数据"
                flat: true
                font.pixelSize: 11
                onClicked: {
                    controller.clearSelection()
                    controller.fitAll()
                    dialog.close()
                }
            }
            Item { Layout.fillWidth: true }
            Button {
                text: "取消"
                flat: true
                onClicked: dialog.close()
            }
            Button {
                text: "确定"
                highlighted: true
                onClicked: dialog.apply()
            }
        }
    }
}
