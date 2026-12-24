import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

TextEdit {
    id: input
    objectName: "visualText"
    required property var host
    required property var scroll
    readonly property var controller: host.visual
    readonly property bool changing: controller ? controller.building : false
    property bool ready: false
    property real savedY: 0
    property real retainedHeight: 0

    // Clearing the rich document briefly reports a one-line height. Keep the
    // old viewport intact until the replacement has finished laying out.
    onChangingChanged: {
        if (!ready) return
        if (changing) {
            savedY = scroll.contentY
            retainedHeight = scroll.contentHeight
        } else {
            retainedHeight = 0
            scroll.contentY = scroll.clampContentY(savedY)
            updateViewport()
        }
    }

    visible: host.visualMode
    x: Math.round((scroll.width - width) / 2)
    y: Math.max(0, Math.max(42, Math.round(host.height * 0.05)) - host.footerHeight)
    width: host.editorWidth
    height: Math.max(scroll.height - y - 96, implicitHeight + 20)
    font.family: backend.editorFont
    font.pixelSize: host.editorFontPixelSize
    textFormat: TextEdit.RichText
    wrapMode: TextEdit.Wrap
    renderType: Screen.devicePixelRatio % 1 === 0 ? TextEdit.NativeRendering : TextEdit.QtRendering
    selectByMouse: true
    persistentSelection: true
    activeFocusOnPress: true
    color: host.textColor
    selectedTextColor: host.selectionTextColor
    selectionColor: host.selectionFill
    cursorDelegate: Rectangle {
        width: 1
        color: input.host.textColor
    }

    function updateViewport() {
        if (ready)
            controller.viewport(scroll.contentY - y, scroll.height)
    }

    function start(sourceDocument) {
        controller.attach(sourceDocument, textDocument, input)
        ready = true
        updateViewport()
        forceActiveFocus()
    }

    onWidthChanged: if (ready) controller.layoutChanged()
    onFontChanged: if (ready) controller.layoutChanged()
    onYChanged: updateViewport()
    onInputMethodComposingChanged: if (ready && !inputMethodComposing) controller.inputSettled()
    onCursorPositionChanged: if (ready && !changing) controller.cursorMoved()
    onCursorRectangleChanged: if (ready && !changing && visible && activeFocus) scroll.ensureCursorVisible()

    Connections {
        target: input.scroll
        function onContentYChanged() { input.updateViewport() }
        function onHeightChanged() { input.updateViewport() }
    }

    Connections {
        target: input.controller
        function onRevealRequested() {
            if (input.visible) input.scroll.ensureCursorVisible()
        }
        function onComposeRequested(kind, value, title, block) {
            composer.edit(kind, value, title, block)
        }
    }

    Keys.priority: Keys.BeforeItem
    Keys.onReleased: function(event) {
        if (ready && [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home,
                      Qt.Key_End, Qt.Key_PageUp, Qt.Key_PageDown].includes(event.key))
            controller.revealSyntax()
    }
    Keys.onPressed: function(event) {
        if (ready && controller.key(event.key, event.modifiers)) {
            event.accepted = true
        } else if (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp) {
            var step = Math.max(font.pixelSize, scroll.height - 2 * font.pixelSize)
            var rect = cursorRectangle
            var targetY = rect.y + rect.height / 2 + (event.key === Qt.Key_PageDown ? step : -step)
            var target = positionAt(rect.x, Math.max(0, targetY))
            if (event.modifiers & Qt.ShiftModifier)
                moveCursorSelection(target, TextEdit.SelectCharacters)
            else
                cursorPosition = target
            event.accepted = true
        }
    }

    TapHandler {
        id: syntaxTap
        acceptedButtons: Qt.LeftButton
        gesturePolicy: TapHandler.DragThreshold
        onTapped: function(point, button) {
            if (input.ready)
                input.controller.tap(point.position.x, point.position.y, syntaxTap.point.modifiers)
        }
    }

    HoverHandler {
        id: hover
        cursorShape: input.ready && input.controller.interactive(point.position.x, point.position.y)
                     ? Qt.PointingHandCursor : Qt.IBeamCursor
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: function(point, button) {
            if (!input.ready) return
            if (input.selectionStart === input.selectionEnd)
                input.cursorPosition = input.positionAt(point.position.x, point.position.y)
            actions.table = input.controller.inTable()
            actions.popup()
        }
    }

    Menu {
        id: actions
        property bool table: false
        width: input.host.scaledSize(238)
        font.family: backend.editorFont
        font.pixelSize: input.host.scaledSize(15)
        background: Rectangle {
            color: input.host.panelColor
            border.color: Qt.alpha(backend.themeAccent, .35)
            radius: 6
        }
        MenuItem { text: qsTr("Copy"); enabled: input.selectionStart !== input.selectionEnd; onTriggered: input.controller.copy(false) }
        MenuItem { text: qsTr("Cut"); enabled: input.selectionStart !== input.selectionEnd; onTriggered: input.controller.copy(true) }
        MenuItem { text: qsTr("Paste"); onTriggered: input.controller.paste() }
        MenuSeparator {}
        MenuItem { text: qsTr("Formula"); onTriggered: input.controller.compose("formula") }
        MenuItem { text: qsTr("Link"); onTriggered: input.controller.compose("link") }
        MenuItem { text: qsTr("Local image"); onTriggered: input.controller.compose("image") }
        MenuItem { text: actions.table ? qsTr("Add row below") : qsTr("Table"); onTriggered: input.controller.tableAction(actions.table ? "row" : "insert") }
        MenuItem { text: actions.table ? qsTr("Add column on right") : qsTr("Code block"); onTriggered: actions.table ? input.controller.tableAction("column") : input.controller.insertBlock("code") }
        MenuItem { text: actions.table ? qsTr("Remove row") : qsTr("Task"); onTriggered: actions.table ? input.controller.tableAction("removeRow") : input.controller.insertBlock("task") }
        MenuItem { text: actions.table ? qsTr("Remove column") : qsTr("Quote"); onTriggered: actions.table ? input.controller.tableAction("removeColumn") : input.controller.insertBlock("quote") }
        MenuSeparator {}
        MenuItem { text: qsTr("Markdown source") + "   Ctrl+/"; onTriggered: input.host.toggleSource() }
    }

    CompositionDialog {
        id: composer
        host: input.host
        parent: Overlay.overlay
        onClosed: if (input.visible) input.forceActiveFocus()
    }
}
