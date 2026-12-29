import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    property var theme
    property real imeHeight: 0   // 键盘遮挡的高度，由主界面注入
    property var files: []
    property bool publicStorage: false
    property var selectedFiles: []

    modal: true
    // 顶部对齐而不是居中：键盘弹出时窗口变矮，这里只缩短弹窗高度，
    // 顶部始终不动；居中的话弹窗会跟着中间的窗口尺寸上下来回跳（看着像"漂移"）
    x: (parent ? parent.width - width : 0) / 2
    y: 16
    // 高度：给足内容高度，屏幕（横屏/键盘）不够时收缩并由内部滚动
    width: Math.min(parent ? parent.width - 24 : 360, 440)
    height: Math.min(parent ? parent.height - imeHeight - 32 : 660, 660)
    padding: 0

    readonly property var kinds: ["FDSNWS", "WWS", "SeedLink", "EWS", "模拟源", "本地文件"]
    property int kindIndex: 0

    background: Rectangle {
        color: dialog.theme.surface
        radius: 12
        border.color: "#243040"
    }

    function withKind(index) {
        kindIndex = index
        switch (index) {
        case 0: endpointField.text = "https://service.earthscope.org"; break
        case 1: endpointField.text = "https://www.iris.washington.edu"; break
        case 2: endpointField.text = "rtserve.earthscope.org:18000"; break
        case 3: endpointField.text = "127.0.0.1:16022"; break
        default: break
        }
        // 位置码：留空表示只取“无位置码”的数据流，"*" 表示全部位置码
        locField.text = index === 2 ? "" : "*"
        chaField.text = index === 2 ? "BHZ" : "BH?"
    }

    function connectSource() {
        const params = {
            "kind": "",
            "endpoint": endpointField.text.trim(),
            "network": netField.text.trim(),
            "station": staField.text.trim(),
            "location": locField.text.trim(),
            "channel": chaField.text.trim(),
            "duration": parseInt(durationField.text) || 600,
            "refresh": parseInt(refreshField.text) || 5,
            "channels": parseInt(channelsField.text) || 12
        }
        switch (kindIndex) {
        case 0: params.kind = "fdsn"; break
        case 1: params.kind = "wws"; break
        case 2: params.kind = "seedlink"; break
        case 3: params.kind = "ews"; break
        case 4: params.kind = "demo"; break
        case 5:
            params.kind = "file"
            params.files = dialog.selectedFiles
            break
        }
        const error = controller.addSource(params)
        if (error && error.length > 0)
            controller.notify(error)
        dialog.close()
    }

    onOpened: {
        files = controller.localFiles()
        selectedFiles = []
        publicStorage = controller.publicStorageGranted()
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
                text: "添加数据源"
                color: dialog.theme.text
                font.pixelSize: 16
                font.bold: true
            }
            Text {
                text: "支持在线 FDSNWS / WWS / SeedLink / EWS 与本地 SEED、miniSEED、SAC 文件"
                color: dialog.theme.textDim
                font.pixelSize: 10
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            ComboBox {
                id: kindBox
                Layout.fillWidth: true
                model: dialog.kinds
                currentIndex: dialog.kindIndex
                onActivated: dialog.withKind(currentIndex)
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 8
                rowSpacing: 6
                visible: dialog.kindIndex < 4

                Text { text: "服务器"; color: dialog.theme.textDim; font.pixelSize: 11 }
                TextField {
                    id: endpointField
                    Layout.fillWidth: true
                    font.pixelSize: 11
                    placeholderText: "host:port 或 https://..."
                }

                Text { text: "台网 / 台站"; color: dialog.theme.textDim; font.pixelSize: 11 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    TextField {
                        id: netField
                        Layout.preferredWidth: 60
                        text: "*"
                        font.pixelSize: 11
                    }
                    TextField {
                        id: staField
                        Layout.fillWidth: true
                        text: "*"
                        font.pixelSize: 11
                    }
                }

                Text { text: "位置 / 通道"; color: dialog.theme.textDim; font.pixelSize: 11 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    TextField {
                        id: locField
                        Layout.preferredWidth: 60
                        text: "*"
                        placeholderText: "空=无位置码"
                        font.pixelSize: 11
                    }
                    TextField {
                        id: chaField
                        Layout.fillWidth: true
                        text: dialog.kindIndex === 2 ? "BHZ" : "BH?"
                        font.pixelSize: 11
                    }
                }

                Text { text: "时长 / 刷新(秒)"; color: dialog.theme.textDim; font.pixelSize: 11 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    TextField {
                        id: durationField
                        Layout.fillWidth: true
                        text: "600"
                        font.pixelSize: 11
                        validator: IntValidator { bottom: 10; top: 86400 }
                    }
                    TextField {
                        id: refreshField
                        Layout.preferredWidth: 70
                        text: "5"
                        font.pixelSize: 11
                        validator: IntValidator { bottom: 1; top: 600 }
                    }
                }
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                visible: dialog.kindIndex === 4
                Text { text: "通道数"; color: dialog.theme.textDim; font.pixelSize: 11 }
                TextField {
                    id: channelsField
                    Layout.fillWidth: true
                    text: "12"
                    font.pixelSize: 11
                    validator: IntValidator { bottom: 1; top: 256 }
                }
                Text {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    text: "模拟源用于无网络环境演示与 100+ 通道性能压测"
                    color: dialog.theme.textDim
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.kindIndex === 5
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        text: "应用目录中的波形文件"
                        color: dialog.theme.textDim
                        font.pixelSize: 11
                        Layout.fillWidth: true
                    }
                    Button {
                        text: "重新扫描"
                        flat: true
                        onClicked: {
                            dialog.files = controller.localFiles()
                            dialog.selectedFiles = []
                            dialog.publicStorage = controller.publicStorageGranted()
                        }
                    }
                    Button {
                        text: "存储权限"
                        flat: true
                        visible: !dialog.publicStorage
                        onClicked: {
                            controller.requestStorageAccess()
                            dialog.publicStorage = controller.publicStorageGranted()
                        }
                    }
                }

                Text {
                    Layout.fillWidth: true
                    visible: !dialog.publicStorage
                    text: "未获得公共目录权限：只能看到应用目录 " + controller.workDirPath()
                         + " 下的文件；授权后可浏览 Documents / Download。"
                    color: dialog.theme.textDim
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    text: "已扫描目录：\n" + controller.localFileDirs().join("\n")
                    color: dialog.theme.textDim
                    font.pixelSize: 9
                    wrapMode: Text.WrapAnywhere
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 120
                    clip: true
                    model: dialog.files
                    spacing: 2

                    delegate: RowLayout {
                        required property var modelData
                        width: ListView.view.width
                        spacing: 4
                        CheckBox {
                            checked: dialog.selectedFiles.indexOf(modelData.path) >= 0
                            onToggled: {
                                const list = dialog.selectedFiles.slice()
                                const pos = list.indexOf(modelData.path)
                                if (checked && pos < 0)
                                    list.push(modelData.path)
                                else if (!checked && pos >= 0)
                                    list.splice(pos, 1)
                                dialog.selectedFiles = list
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Text {
                                text: modelData.name
                                color: dialog.theme.text
                                font.pixelSize: 11
                                elide: Text.ElideMiddle
                                Layout.fillWidth: true
                            }
                            Text {
                                text: modelData.size
                                color: dialog.theme.textDim
                                font.pixelSize: 9
                            }
                        }
                    }
                }
                Text {
                    visible: dialog.files.length === 0
                    text: "未发现波形文件。请把 .mseed / .seed / .sac 放到上述任一目录（含其子目录）后点「重新扫描」；若未授权，请先点「存储权限」开启所有文件访问。"
                    color: dialog.theme.textDim
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }
        }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 16
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: "取消"
                flat: true
                onClicked: dialog.close()
            }
            Button {
                text: "连接"
                highlighted: true
                enabled: dialog.kindIndex !== 5 || dialog.selectedFiles.length > 0
                onClicked: dialog.connectSource()
            }
        }
    }

    Component.onCompleted: withKind(0)
}
