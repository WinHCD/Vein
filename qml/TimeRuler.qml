import QtQuick

Item {
    id: ruler
    property var theme
    property var ticks: []
    clip: true

    Repeater {
        model: ruler.ticks
        delegate: Item {
            required property var modelData
            x: modelData.x - width / 2
            width: Math.max(46, labelText.implicitWidth + 6)
            height: ruler.height

            Rectangle {
                x: parent.width / 2 - 0.5
                width: 1
                height: 5
                color: ruler.theme.grid
            }
            Text {
                id: labelText
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 5
                text: modelData.label
                color: ruler.theme.textDim
                font.pixelSize: 9
            }
        }
    }
}
