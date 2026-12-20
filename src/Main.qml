import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1040
    height: 680
    minimumWidth: 740
    minimumHeight: 480
    visible: true
    title: "OmaDotfiles"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool typing: addDialog.opened || commitDialog.opened || repoDialog.opened || help.opened

    function statusLabel(status) {
        if (status === "linked") return qsTr("Linked")
        if (status === "modified") return qsTr("Modified")
        if (status === "conflict") return qsTr("Conflict")
        if (status === "unlinked") return qsTr("Unlinked")
        if (status === "untracked") return qsTr("Untracked")
        return qsTr("Missing")
    }

    function statusColor(status) {
        if (status === "linked") return theme.colors.green || theme.accent
        if (status === "modified") return theme.colors.yellow || theme.accent
        if (status === "conflict") return theme.colors.red || theme.accent
        if (status === "unlinked") return theme.accent
        return Qt.alpha(theme.foreground, 0.72)
    }

    function performPrimaryAction() {
        var item = backend.selectedItem
        if (!item || !item.relPath) return
        if (item.status === "untracked")
            backend.trackItem(item.relPath)
        else if (item.status === "unlinked" || item.status === "conflict")
            backend.deployItem(item.relPath)
    }

    Shortcut { sequence: "Up"; enabled: !win.typing; onActivated: if (backend.selectedIndex > 0) backend.selectedIndex = backend.selectedIndex - 1 }
    Shortcut { sequence: "Down"; enabled: !win.typing; onActivated: if (backend.selectedIndex + 1 < backend.items.length) backend.selectedIndex = backend.selectedIndex + 1 }
    Shortcut { sequence: "K"; enabled: !win.typing; onActivated: if (backend.selectedIndex > 0) backend.selectedIndex = backend.selectedIndex - 1 }
    Shortcut { sequence: "J"; enabled: !win.typing; onActivated: if (backend.selectedIndex + 1 < backend.items.length) backend.selectedIndex = backend.selectedIndex + 1 }
    Shortcut { sequence: "Space"; enabled: !win.typing && !backend.busy; onActivated: win.performPrimaryAction() }
    Shortcut {
        sequence: "X"
        enabled: !win.typing && !backend.busy && backend.selectedItem.inRepo === true
        onActivated: backend.toggleItemSelected(backend.selectedItem.relPath)
    }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: addDialog.open() }
    Shortcut { sequence: "D"; enabled: !win.typing && !backend.busy && backend.selectedCount > 0; onActivated: backend.deploySelected() }
    Shortcut { sequence: "C"; enabled: !win.typing && !backend.busy && backend.dirtyCount > 0; onActivated: commitDialog.open() }
    Shortcut { sequence: "P"; enabled: !win.typing && !backend.busy; onActivated: backend.pushRepo() }
    Shortcut { sequence: "L"; enabled: !win.typing && !backend.busy; onActivated: backend.pullRepo() }
    Shortcut { sequence: "R"; enabled: !win.typing && !backend.busy; onActivated: backend.refresh() }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: repoDialog.open() }
    Shortcut { sequence: "?"; enabled: !addDialog.opened && !commitDialog.opened && !repoDialog.opened; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // Left pane: repository summary + dotfile list
            Rectangle {
                Layout.preferredWidth: 320
                Layout.fillHeight: true
                color: theme.colors.lighter_background || theme.background

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: "OmaDotfiles"
                                font.pixelSize: 18
                                font.bold: true
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: backend.repoInitialized
                                    ? qsTr("%1 · %Ln tracked", "", backend.trackedCount).arg(backend.branchName)
                                    : qsTr("Repository not initialized")
                                font.pixelSize: 12
                                opacity: 0.7
                                elide: Text.ElideRight
                            }
                        }

                        ToolButton {
                            objectName: "settingsButton"
                            text: "⚙"
                            Material.roundedScale: theme.radius
                            onClicked: repoDialog.open()
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Repository settings (S)")
                        }

                        ToolButton {
                            objectName: "refreshButton"
                            text: "↻"
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: backend.refresh()
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Refresh (R)")
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: theme.colors.selection || theme.foreground
                        opacity: 0.4
                    }

                    RowLayout {
                        visible: backend.trackedCount > 0
                        Layout.fillWidth: true
                        spacing: 6

                        Label {
                            objectName: "selectionSummary"
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: qsTr("%1 / %2 selected").arg(backend.selectedCount).arg(backend.trackedCount)
                            font.pixelSize: 12
                            opacity: 0.75
                            elide: Text.ElideRight
                        }

                        ToolButton {
                            objectName: "selectAllButton"
                            text: qsTr("All")
                            font.pixelSize: 12
                            enabled: !backend.busy && backend.selectedCount < backend.trackedCount
                            Material.roundedScale: theme.radius
                            onClicked: backend.selectAllItems()
                        }

                        ToolButton {
                            objectName: "selectNoneButton"
                            text: qsTr("None")
                            font.pixelSize: 12
                            enabled: !backend.busy && backend.selectedCount > 0
                            Material.roundedScale: theme.radius
                            onClicked: backend.deselectAllItems()
                        }
                    }

                    ListView {
                        id: list
                        objectName: "dotfilesList"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 2
                        model: backend.items
                        currentIndex: backend.selectedIndex

                        delegate: Rectangle {
                            required property int index
                            required property var modelData
                            width: ListView.view.width
                            height: 50
                            radius: Math.min(4, theme.radius)
                            color: index === backend.selectedIndex
                                ? (theme.colors.selection || theme.accent)
                                : (rowHover.containsMouse ? Qt.alpha(theme.foreground, 0.06) : "transparent")

                            MouseArea {
                                id: rowHover
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: backend.selectedIndex = index
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: modelData.inRepo ? 4 : 10
                                anchors.rightMargin: 10
                                spacing: 6

                                CheckBox {
                                    visible: modelData.inRepo === true
                                    checked: modelData.selected === true
                                    enabled: !backend.busy
                                    padding: 0
                                    implicitWidth: 28
                                    implicitHeight: 28
                                    onToggled: {
                                        backend.selectedIndex = index
                                        backend.setItemSelected(modelData.relPath, checked)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1

                                    Label {
                                        Layout.fillWidth: true
                                        textFormat: Text.PlainText
                                        text: modelData.name
                                        font.pixelSize: 13
                                        font.bold: index === backend.selectedIndex
                                        elide: Text.ElideRight
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        textFormat: Text.PlainText
                                        text: "~/" + modelData.relPath
                                        font.pixelSize: 11
                                        opacity: 0.65
                                        elide: Text.ElideRight
                                    }
                                }

                                Rectangle {
                                    implicitWidth: badgeLabel.implicitWidth + 12
                                    implicitHeight: badgeLabel.implicitHeight + 4
                                    radius: Math.min(4, theme.radius)
                                    color: Qt.alpha(win.statusColor(modelData.status), 0.18)

                                    Label {
                                        id: badgeLabel
                                        anchors.centerIn: parent
                                        text: win.statusLabel(modelData.status)
                                        font.pixelSize: 11
                                        color: win.statusColor(modelData.status)
                                    }
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Button {
                            objectName: "addButton"
                            Layout.fillWidth: true
                            text: qsTr("Add path")
                            Material.roundedScale: theme.radius
                            onClicked: addDialog.open()
                        }

                        Button {
                            objectName: "deploySelectedButton"
                            Layout.fillWidth: true
                            text: backend.selectedDeployableCount > 0
                                ? qsTr("Deploy selected (%1)").arg(backend.selectedDeployableCount)
                                : qsTr("Deploy selected")
                            enabled: !backend.busy && backend.selectedCount > 0
                            Material.roundedScale: theme.radius
                            onClicked: backend.deploySelected()
                        }
                    }
                }
            }

            Rectangle {
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                color: theme.colors.selection || theme.foreground
                opacity: 0.35
            }

            // Right pane: details, actions, git toolbar, diff viewer
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 24
                    spacing: 14

                    // Git toolbar
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: backend.dirtyCount > 0
                                ? qsTr("%Ln pending Git changes", "", backend.dirtyCount)
                                : qsTr("Working tree clean")
                            font.pixelSize: 13
                            opacity: 0.8
                            elide: Text.ElideRight
                        }

                        BusyIndicator {
                            visible: backend.busy
                            running: backend.busy
                            Layout.preferredWidth: 20
                            Layout.preferredHeight: 20
                        }

                        Button {
                            objectName: "commitButton"
                            text: qsTr("Commit")
                            enabled: !backend.busy && backend.dirtyCount > 0
                            Material.roundedScale: theme.radius
                            onClicked: commitDialog.open()
                        }

                        Button {
                            objectName: "pullButton"
                            text: qsTr("Pull")
                            enabled: !backend.busy && backend.remoteUrl !== ""
                            Material.roundedScale: theme.radius
                            onClicked: backend.pullRepo()
                        }

                        Button {
                            objectName: "pushButton"
                            text: qsTr("Push")
                            enabled: !backend.busy && backend.remoteUrl !== ""
                            Material.roundedScale: theme.radius
                            onClicked: backend.pushRepo()
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: theme.colors.selection || theme.foreground
                        opacity: 0.35
                    }

                    // Selected item header
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        visible: backend.selectedIndex >= 0

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            Label {
                                objectName: "detailTitle"
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: backend.selectedItem.name || ""
                                font.pixelSize: 24
                                font.bold: true
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: backend.selectedItem.relPath
                                    ? qsTr("~/%1 → %2").arg(backend.selectedItem.relPath).arg(backend.selectedItem.repoItemPath || "")
                                    : ""
                                font.pixelSize: 12
                                opacity: 0.7
                                elide: Text.ElideMiddle
                            }
                        }

                        Button {
                            objectName: "primaryActionButton"
                            visible: backend.selectedItem.status === "untracked"
                                  || backend.selectedItem.status === "unlinked"
                            highlighted: true
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: win.performPrimaryAction()
                            contentItem: Label {
                                text: backend.selectedItem.status === "untracked"
                                    ? qsTr("Track & Link")
                                    : qsTr("Deploy")
                                color: theme.accentForeground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }

                        Button {
                            objectName: "untrackButton"
                            visible: backend.selectedItem.status === "linked"
                                  || backend.selectedItem.status === "modified"
                            enabled: !backend.busy
                            text: qsTr("Untrack")
                            Material.roundedScale: theme.radius
                            onClicked: backend.untrackItem(backend.selectedItem.relPath)
                        }

                        Button {
                            objectName: "removeCustomButton"
                            visible: backend.selectedItem.custom === true && !backend.selectedItem.inRepo
                            text: qsTr("Remove")
                            Material.roundedScale: theme.radius
                            onClicked: backend.removeCustomItem(backend.selectedItem.relPath)
                        }
                    }

                    // Conflict resolution options
                    Rectangle {
                        objectName: "conflictCard"
                        visible: backend.selectedItem.status === "conflict"
                        Layout.fillWidth: true
                        implicitHeight: conflictColumn.implicitHeight + 20
                        radius: theme.radius
                        color: Qt.alpha(theme.colors.red || "#e06c75", 0.12)
                        border.color: Qt.alpha(theme.colors.red || "#e06c75", 0.45)
                        border.width: 1

                        ColumnLayout {
                            id: conflictColumn
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 8

                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: qsTr("Conflict: exists in both your repository and your home folder. Choose how to resolve it:")
                                wrapMode: Text.Wrap
                                font.pixelSize: 12
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: 8

                                Button {
                                    objectName: "backupDeployButton"
                                    highlighted: true
                                    enabled: !backend.busy
                                    Material.roundedScale: theme.radius
                                    onClicked: backend.deployItem(backend.selectedItem.relPath)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Save a timestamped backup of your local copy and link the repository version")
                                    contentItem: Label {
                                        text: qsTr("Backup & Deploy")
                                        color: theme.accentForeground
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }

                                Button {
                                    objectName: "keepLocalButton"
                                    text: qsTr("Keep local")
                                    enabled: !backend.busy
                                    Material.roundedScale: theme.radius
                                    onClicked: backend.keepLocalItem(backend.selectedItem.relPath)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Copy your local version into the repository and link it")
                                }

                                Button {
                                    objectName: "replaceLocalButton"
                                    text: qsTr("Replace local")
                                    enabled: !backend.busy
                                    Material.roundedScale: theme.radius
                                    onClicked: backend.replaceLocalWithRepo(backend.selectedItem.relPath)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Discard your local copy and link the repository version")
                                }
                            }
                        }
                    }

                    // Diff / status detail card
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: theme.radius
                        color: theme.colors.lighter_background || theme.background
                        border.color: theme.colors.selection || theme.foreground
                        border.width: 1

                        Flickable {
                            anchors.fill: parent
                            anchors.margins: 14
                            contentWidth: width
                            contentHeight: diffContent.implicitHeight
                            clip: true
                            ScrollBar.vertical: ScrollBar {}

                            Text {
                                id: diffContent
                                objectName: "diffContent"
                                width: parent.width
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                font.family: "monospace"
                                font.pixelSize: 12
                                color: theme.foreground
                                text: {
                                    if (backend.diffText.length > 0)
                                        return backend.diffText
                                    var status = backend.selectedItem.status || ""
                                    if (status === "linked")
                                        return qsTr("Symlinked and up to date with Git.")
                                    if (status === "untracked")
                                        return qsTr("Present in your home folder. Press Space or click Track & Link to copy it into your dotfiles repository and replace it with a symlink.")
                                    if (status === "unlinked")
                                        return qsTr("Stored in your dotfiles repository, not linked in your home folder yet. Press Space or click Deploy to create the symlink.")
                                    if (status === "conflict")
                                        return qsTr("Both copies have identical contents, but are not symlinked yet. Choose an option above to link them.")
                                    if (status === "missing")
                                        return qsTr("Not found on this machine.")
                                    return qsTr("Select a dotfile on the left to inspect its status.")
                                }
                            }
                        }
                    }

                    // Status banner
                    Rectangle {
                        visible: backend.statusMessage.length > 0
                        Layout.fillWidth: true
                        implicitHeight: statusRow.implicitHeight + 12
                        radius: Math.min(4, theme.radius)
                        color: backend.statusError
                            ? Qt.alpha(theme.colors.red || "#e06c75", 0.2)
                            : Qt.alpha(theme.colors.green || theme.accent, 0.16)

                        RowLayout {
                            id: statusRow
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 8
                            spacing: 8

                            Label {
                                objectName: "statusMessage"
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: backend.statusMessage
                                wrapMode: Text.Wrap
                                font.pixelSize: 12
                            }

                            ToolButton {
                                text: "×"
                                Material.roundedScale: theme.radius
                                onClicked: backend.clearStatus()
                            }
                        }
                    }
                }
            }
        }
    }

    // Add custom dotfile path dialog
    Dialog {
        id: addDialog
        objectName: "addDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Add custom dotfile path")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.foreground
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            addPathField.text = ""
            addPathField.forceActiveFocus()
        }
        onAccepted: backend.addCustomItem(addPathField.text)

        ColumnLayout {
            implicitWidth: 360
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                text: qsTr("Path relative to your home folder (file or directory):")
                wrapMode: Text.Wrap
                font.pixelSize: 12
                opacity: 0.8
            }

            TextField {
                id: addPathField
                objectName: "addPathField"
                Layout.fillWidth: true
                implicitWidth: 360
                placeholderText: qsTr(".config/nvim")
                onAccepted: addDialog.accept()
            }
        }
    }

    // Commit dialog
    Dialog {
        id: commitDialog
        objectName: "commitDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Commit changes")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.foreground
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            commitField.text = ""
            commitField.forceActiveFocus()
        }
        onAccepted: backend.commitChanges(commitField.text)

        ColumnLayout {
            implicitWidth: 380
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: commitField
                objectName: "commitField"
                Layout.fillWidth: true
                implicitWidth: 380
                placeholderText: qsTr("Commit message")
                onAccepted: commitDialog.accept()
            }
        }
    }

    // Repository & remote settings dialog
    Dialog {
        id: repoDialog
        objectName: "repoDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Repository settings")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.foreground
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            repoPathField.text = backend.repoPath
            remoteUrlField.text = backend.remoteUrl
            repoPathField.forceActiveFocus()
        }
        onAccepted: backend.setRepoSettings(repoPathField.text, remoteUrlField.text)

        ColumnLayout {
            implicitWidth: 460
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                TextField {
                    id: repoPathField
                    objectName: "repoPathField"
                    Layout.fillWidth: true
                    implicitWidth: 340
                    placeholderText: qsTr("Local repository folder")
                }

                Button {
                    objectName: "browseRepoButton"
                    text: qsTr("Browse…")
                    Material.roundedScale: theme.radius
                    onClicked: backend.pickRepoFolder(repoPathField.text)
                }
            }

            Connections {
                target: backend
                function onRepoFolderPicked(path) {
                    repoPathField.text = path
                }
            }

            TextField {
                id: remoteUrlField
                objectName: "remoteUrlField"
                Layout.fillWidth: true
                implicitWidth: 460
                placeholderText: qsTr("Git remote URL (e.g. git@github.com:user/dotfiles.git)")
                onAccepted: repoDialog.accept()
            }
        }
    }

    // Keyboard shortcuts overlay
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 20
        Material.roundedScale: theme.radius
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.foreground
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 16
                font.bold: true
            }

            GridLayout {
                columns: 2
                columnSpacing: 20
                rowSpacing: 6

                Label { text: "↑ / ↓ / J / K"; opacity: 0.7 }
                Label { text: qsTr("Select dotfile") }

                Label { text: "Space"; opacity: 0.7 }
                Label { text: qsTr("Track or deploy selected") }

                Label { text: "X"; opacity: 0.7 }
                Label { text: qsTr("Toggle config selection") }

                Label { text: "N"; opacity: 0.7 }
                Label { text: qsTr("Add custom path") }

                Label { text: "D"; opacity: 0.7 }
                Label { text: qsTr("Deploy selected dotfiles") }

                Label { text: "C"; opacity: 0.7 }
                Label { text: qsTr("Commit changes") }

                Label { text: "P / L"; opacity: 0.7 }
                Label { text: qsTr("Push / Pull remote") }

                Label { text: "R"; opacity: 0.7 }
                Label { text: qsTr("Refresh status") }

                Label { text: "S"; opacity: 0.7 }
                Label { text: qsTr("Repository settings") }

                Label { text: "?"; opacity: 0.7 }
                Label { text: qsTr("Show shortcuts") }

                Label { text: "Q"; opacity: 0.7 }
                Label { text: qsTr("Quit") }
            }
        }
    }
}
