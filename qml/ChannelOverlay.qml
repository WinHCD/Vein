import QtQuick

Item {
    id: overlay
    property var theme
    property var rows: []
    property var scaleLabels: []
    enabled: false
    clip: true

    function scaleInfoFor(index) {
        for (let i = 0; i < scaleLabels.length; ++i) {
            if (scaleLabels[i].index === index)
                return scaleLabels[i]
        }
        return null
    }

    function fmt(v) {
        const a = Math.abs(v)
        if (a >= 100000 || (a > 0 && a < 0.01))
            return v.toExponential(1)
        return Number(v.toPrecision(4)).toString()
    }

    Repeater {
        model: overlay.rows
        delegate: Item {
            required property var modelData
            property var scaleInfo: overlay.scaleInfoFor(modelData.index)
            y: modelData.y
            width: overlay.width
            height: modelData.height

            Rectangle {
                anchors.fill: parent
                visible: modelData.selected
                color: overlay.theme.selection
                opacity: 0.10
            }

            Rectangle {
                x: 4
                y: 3
                width: label.implicitWidth + 10
                height: 16
                radius: 3
                color: overlay.theme.labelBg
                opacity: 0.88

                Text {
                    id: label
                    anchors.centerIn: parent
                    text: modelData.label
                    color: modelData.selected ? overlay.theme.cursor : overlay.theme.text
                    font.pixelSize: 9
                    font.bold: modelData.selected
                }
            }

            Text {
                visible: modelData.height >= 34
                x: 6
                y: 21
                text: modelData.detail
                color: overlay.theme.textDim
                font.pixelSize: 8
            }

            // 右侧量程标注：上边界 / 中线 / 下边界（counts）
            Text {
                visible: modelData.height >= 40 && !!scaleInfo
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.top: parent.top
                anchors.topMargin: 2
                text: scaleInfo ? overlay.fmt(scaleInfo.top) : ""
                color: overlay.theme.textDim
                font.pixelSize: 8
            }
            Text {
                visible: modelData.height >= 40 && !!scaleInfo
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                text: scaleInfo ? overlay.fmt(scaleInfo.mid) : ""
                color: overlay.theme.textDim
                font.pixelSize: 8
            }
            Text {
                visible: modelData.height >= 40 && !!scaleInfo
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 2
                text: scaleInfo ? overlay.fmt(scaleInfo.bottom) : ""
                color: overlay.theme.textDim
                font.pixelSize: 8
            }
        }
    }
}
