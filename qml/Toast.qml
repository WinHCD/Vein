import QtQuick
import QtQuick.Controls

Popup {
    id: toast
    property var theme
    property string message: ""

    width: Math.min(parent ? parent.width - 48 : 300, 420)
    height: contentText.implicitHeight + 22
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? parent.height - height - 92 : 0
    padding: 0
    closePolicy: Popup.NoAutoClose

    background: Rectangle {
        color: "#D9202B38"
        radius: 8
        border.color: "#33414F"
    }

    contentItem: Text {
        id: contentText
        text: toast.message
        color: toast.theme.text
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        padding: 10
    }

    Timer {
        id: hideTimer
        interval: 2600
        onTriggered: toast.close()
    }

    function show(text) {
        message = text
        open()
        hideTimer.restart()
    }
}
