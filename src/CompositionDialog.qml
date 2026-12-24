import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: root
    objectName: "compositionDialog"
    required property var host
    property string kind: ""
    readonly property bool math: kind === "formula"
    readonly property bool image: kind === "image"
    property string error: ""
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(host.width - 48, host.scaledSize(650))
    height: Math.min(host.height - 36, implicitHeight)
    anchors.centerIn: parent
    padding: host.scaledSize(20)
    background: Rectangle {
        color: root.host.pageColor
        border.color: Qt.alpha(backend.themeAccent, .6)
        radius: 8
    }
    Overlay.modal: Rectangle {
        color: Qt.alpha(root.host.pageColor, .7)
    }

    function edit(type, value, title, display) {
        kind = type
        error = ""
        labelField.text = title
        source.text = value
        sourceScroll.contentY = 0
        block.checked = display
        open()
        source.forceActiveFocus()
        source.cursorPosition = source.length
        previewDelay.restart()
    }

    function commit() {
        if (!source.text.trim().length) return
        if (math) {
            error = host.visual.preview(preview, source.text, block.checked)
            if (error.length > 0) return
        }
        host.visual.acceptComposition(source.text, labelField.text, block.checked)
        close()
    }

    Timer {
        id: previewDelay
        interval: 90
        onTriggered: {
            if (root.math && root.visible && root.host.visual)
                root.error = root.host.visual.preview(preview, source.text, block.checked)
        }
    }

    contentItem: ColumnLayout {
        spacing: root.host.scaledSize(12)
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: root.math ? qsTr("Formula") : root.image ? qsTr("Local image") : qsTr("Link")
                font.family: backend.editorFont
                font.pixelSize: root.host.scaledSize(18)
                font.bold: true
                color: root.host.textColor
                Layout.fillWidth: true
            }
            CheckBox {
                id: block
                visible: root.math
                text: qsTr("Display on its own line")
                onCheckedChanged: previewDelay.restart()
            }
        }
        TextField {
            id: labelField
            objectName: "compositionLabel"
            visible: !root.math
            placeholderText: root.image ? qsTr("Image description") : qsTr("link text")
            color: root.host.textColor
            font.family: backend.editorFont
            font.pixelSize: root.host.scaledSize(16)
            Layout.fillWidth: true
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: root.host.scaledSize(root.math && block.checked ? 158 : 76)
            Layout.minimumHeight: root.host.scaledSize(48)
            color: root.host.panelColor
            radius: 5
            Flickable {
                id: sourceScroll
                anchors.fill: parent
                anchors.margins: root.host.scaledSize(10)
                contentWidth: width
                contentHeight: Math.max(height, source.implicitHeight + 3)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                TextEdit {
                    id: source
                    objectName: "compositionSource"
                    width: sourceScroll.width
                    height: Math.max(implicitHeight, sourceScroll.height)
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    selectByMouse: true
                    color: root.host.textColor
                    selectionColor: root.host.selectionFill
                    selectedTextColor: root.host.selectionTextColor
                    font.family: backend.editorFont
                    font.pixelSize: root.host.scaledSize(16)
                    onTextChanged: previewDelay.restart()
                    onCursorRectangleChanged: {
                        const r = cursorRectangle
                        if (r.y < sourceScroll.contentY)
                            sourceScroll.contentY = Math.max(0, r.y)
                        else if (r.y + r.height > sourceScroll.contentY + sourceScroll.height)
                            sourceScroll.contentY = Math.max(0, r.y + r.height - sourceScroll.height)
                    }
                    Keys.onPressed: function(event) {
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                && (!root.math || (event.modifiers & Qt.ControlModifier))) {
                            root.commit()
                            event.accepted = true
                        }
                    }
                    Text {
                        text: root.math ? "\\frac{1}{2}" : root.image ? "./image.png" : "https://"
                        visible: !source.length && !source.inputMethodComposing
                        font: source.font
                        color: root.host.mutedColor
                        opacity: .75
                    }
                }
            }
        }

        Item {
            id: preview
            visible: root.math
            Layout.fillWidth: true
            Layout.preferredHeight: root.host.scaledSize(block.checked ? 128 : 68)
            Layout.minimumHeight: root.host.scaledSize(44)
            onWidthChanged: previewDelay.restart()
            Label {
                text: root.error
                color: root.host.textColor
                anchors.centerIn: parent
                width: parent.width
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                visible: root.error.length > 0
                textFormat: Text.PlainText
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: "Ctrl+Enter"
                color: root.host.mutedColor
                font.family: backend.editorFont
                font.pixelSize: root.host.scaledSize(13)
            }
            Button { text: qsTr("&Cancel"); flat: true; onClicked: root.reject() }
            Button {
                text: qsTr("Apply")
                objectName: "compositionApply"
                highlighted: true
                enabled: source.text.trim().length > 0
                onClicked: root.commit()
            }
        }
    }
}
