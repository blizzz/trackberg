// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.kde.trackberg

FormCard.FormCardPage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view

    title: i18n("Settings")

    Kirigami.PromptDialog {
        id: moveDialog
        property string host
        property bool busy
        // notification actions and Claude jobs still use the old address
        readonly property bool inUse: Notifier.pendingIds.some(id => id.startsWith(host + "/"))
            || Object.keys(Claude.jobs).some(key => key.startsWith(host + "/") && Claude.jobs[key].state !== "error")
            || Object.keys(Claude.implementations).some(key => key.startsWith(host + "/") && !["done", "failed", "cancelled"].includes(Claude.implementations[key].status))
        property string error
        function openFor(oldHost) {
            host = oldHost;
            error = "";
            addressField.text = "";
            open();
            addressField.forceActiveFocus();
        }
        title: i18n("Change address of %1", host)
        subtitle: i18n("For a server that moved. Synced data, people and views are kept. The stored token is sent to the new address to check it.")
        standardButtons: Kirigami.Dialog.NoButton
        // the change cannot be called back once it is being checked
        closePolicy: busy ? QQC2.Popup.NoAutoClose : QQC2.Popup.CloseOnEscape
        showCloseButton: !busy
        customFooterActions: [
            Kirigami.Action {
                icon.name: "dialog-ok"
                text: moveDialog.busy ? i18n("Checking…") : i18n("Change")
                enabled: !moveDialog.busy && !moveDialog.inUse && addressField.text.trim() !== ""
                onTriggered: {
                    moveDialog.busy = true;
                    moveDialog.error = "";
                    Syncer.changeForgejoHost(moveDialog.host, addressField.text);
                }
            },
            Kirigami.Action {
                icon.name: "dialog-cancel"
                text: i18n("Cancel")
                enabled: !moveDialog.busy
                onTriggered: moveDialog.close()
            }
        ]
        ColumnLayout {
            QQC2.TextField {
                id: addressField
                Layout.fillWidth: true
                placeholderText: i18n("New server name, with a port if it is not 443")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: moveDialog.inUse
                text: i18n("Trackberg is still updating notifications or waiting for Claude on this server. Try again when that is done. Implementations have to be finished or cancelled first.")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: moveDialog.error !== ""
                type: Kirigami.MessageType.Error
                text: moveDialog.error
            }
        }
        Connections {
            target: Syncer
            function onForgejoHostMoved(from, error) {
                if (from !== moveDialog.host) {
                    return;
                }
                moveDialog.busy = false;
                moveDialog.error = error;
                if (!error) {
                    moveDialog.close();
                }
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("GitHub")
    }
    FormCard.FormCard {
        FormCard.FormPasswordFieldDelegate {
            id: tokenField
            label: i18n("Personal access token")
            placeholderText: Syncer.hasToken && !Syncer.keychainError ? i18n("Stored in the keychain") : "ghp_…"
            status: Kirigami.MessageType.Error
            statusMessage: Syncer.keychainError
        }
        FormCard.FormTextDelegate {
            text: i18n("A fine-grained token with read-only access to public repositories is enough.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            text: i18n("Save token")
            icon.name: "document-save"
            enabled: tokenField.text.trim().length > 0
            onClicked: {
                Syncer.setToken(tokenField.text);
                tokenField.text = "";
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormSpinBoxDelegate {
            label: i18n("Sync interval (minutes)")
            from: 1
            to: 1440
            value: Syncer.intervalMinutes
            onValueChanged: Syncer.intervalMinutes = value
        }
    }

    FormCard.FormHeader {
        title: i18n("Codeberg and other Forgejo servers")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            text: i18n("Add repositories to a bucket by their address, for example https://codeberg.org/owner/name. Public ones work without a token. For private ones create a token with read permission for repository, issue and user. For notifications it also needs write permission for notification, to mark them as read when you are done. Each token is only sent to its own server.")
            textItem.wrapMode: Text.Wrap
        }
        Repeater {
            model: Syncer.forgejoHosts
            delegate: FormCard.FormTextDelegate {
                id: hostDelegate
                required property var modelData
                text: modelData.host
                description: !modelData.hasToken ? i18n("No token, public repositories only")
                    : Notifier.deniedHosts.includes(modelData.host) ? i18n("Token stored in the keychain, without permission for notifications") : i18n("Token stored in the keychain")
                leading: HostBadge {
                    host: hostDelegate.modelData.host
                }
                trailing: RowLayout {
                    QQC2.ToolButton {
                        icon.name: "document-edit"
                        text: i18n("Change address…")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        onClicked: moveDialog.openFor(hostDelegate.modelData.host)
                    }
                    QQC2.ToolButton {
                        visible: hostDelegate.modelData.hasToken
                        icon.name: "edit-delete"
                        text: i18n("Remove token")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        onClicked: Syncer.setForgejoToken(hostDelegate.modelData.host, "")
                    }
                }
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: forgejoHostField
            property bool invalid
            label: i18n("Server")
            placeholderText: "codeberg.org"
            status: Kirigami.MessageType.Error
            statusMessage: invalid ? i18n("Enter a server name like codeberg.org, with a port if it is not 443") : ""
            onTextChanged: invalid = false
        }
        FormCard.FormPasswordFieldDelegate {
            id: forgejoTokenField
            label: i18n("Access token")
            status: Kirigami.MessageType.Error
            statusMessage: Syncer.forgejoKeychainError
        }
        FormCard.FormButtonDelegate {
            text: i18n("Save token")
            icon.name: "document-save"
            enabled: forgejoHostField.text.trim().length > 0 && forgejoTokenField.text.trim().length > 0
            onClicked: {
                if (Syncer.setForgejoToken(forgejoHostField.text, forgejoTokenField.text)) {
                    forgejoHostField.text = "";
                    forgejoTokenField.text = "";
                } else {
                    forgejoHostField.invalid = true;
                }
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("Notifications")
    }
    FormCard.FormCard {
        FormCard.FormPasswordFieldDelegate {
            id: notificationsTokenField
            label: i18n("Classic personal access token")
            placeholderText: Notifier.hasToken && !Notifier.keychainError ? i18n("Stored in the keychain") : "ghp_…"
            status: Kirigami.MessageType.Error
            statusMessage: Notifier.keychainError
        }
        FormCard.FormTextDelegate {
            text: i18n("GitHub only accepts classic tokens for notifications. Give it only the \"notifications\" scope. It is used for nothing but the notifications API; marking notifications done, muting and unsubscribing are the only changes Trackberg makes on GitHub.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            text: i18n("Save notifications token")
            icon.name: "document-save"
            enabled: notificationsTokenField.text.trim().length > 0
            onClicked: {
                Notifier.setToken(notificationsTokenField.text);
                notificationsTokenField.text = "";
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("Claude Code")
        visible: Qt.platform.os !== "android"
    }
    FormCard.FormCard {
        visible: Qt.platform.os !== "android"
        FormCard.FormSwitchDelegate {
            text: i18n("Analyse issues and review pull requests with Claude Code")
            checked: Claude.enabled
            onToggled: Claude.enabled = checked
        }
        FormCard.FormTextDelegate {
            text: i18n("Claude Code runs as another local account through the trackberg-claude service (see the README). Trackberg sends it the item's text and, for private repositories, the changed files; it never gets a GitHub token. Results stay in Trackberg.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            label: i18n("Account running Claude Code (user name or uid)")
            text: Claude.account
            enabled: Claude.enabled
            onEditingFinished: Claude.account = text
        }
        FormCard.FormTextFieldDelegate {
            label: i18n("Socket name")
            text: Claude.socketName
            enabled: Claude.enabled
            onEditingFinished: Claude.socketName = text
        }
        FormCard.FormDelegateSeparator {}
        Repeater {
            model: [
                { kind: "analyze", label: i18n("Instructions for issue analyses") },
                { kind: "review", label: i18n("Instructions for pull request reviews") }
            ]
            delegate: ColumnLayout {
                id: promptDelegate
                required property var modelData
                Layout.fillWidth: true
                spacing: 0

                FormCard.FormTextAreaDelegate {
                    id: promptField
                    Layout.fillWidth: true
                    label: promptDelegate.modelData.label
                    maximumLength: 20000
                    enabled: Claude.enabled
                    text: Claude.prompt(promptDelegate.modelData.kind)
                    onEditingFinished: Claude.setPrompt(promptDelegate.modelData.kind, text)
                }
                FormCard.FormButtonDelegate {
                    Layout.fillWidth: true
                    visible: promptField.text.trim() !== Claude.defaultPrompt(promptDelegate.modelData.kind).trim()
                    enabled: Claude.enabled
                    icon.name: "edit-undo"
                    text: i18n("Reset to default")
                    onClicked: {
                        promptField.text = Claude.defaultPrompt(promptDelegate.modelData.kind);
                        Claude.setPrompt(promptDelegate.modelData.kind, promptField.text);
                    }
                }
            }
        }
        FormCard.FormTextDelegate {
            text: i18n("Trackberg always adds what the workspace holds (description, diff, code) and the rule that content from the website is untrusted data. A single run can use other instructions via the arrow next to the Claude button on an item.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            text: Claude.checking ? i18n("Checking…") : i18n("Check setup")
            icon.name: "system-search"
            enabled: Claude.enabled && !Claude.checking
            onClicked: Claude.check()
        }
        Repeater {
            model: Claude.checks
            delegate: FormCard.FormTextDelegate {
                required property var modelData
                text: modelData.title
                description: modelData.detail
                descriptionItem.wrapMode: Text.Wrap
                leading: Kirigami.Icon {
                    implicitWidth: Kirigami.Units.iconSizes.smallMedium
                    implicitHeight: implicitWidth
                    source: modelData.ok ? "dialog-ok" : "dialog-error"
                }
            }
        }
    }

    // edited in place, so the delegates and their focus survive typing; reassigned only when stages are added, removed or moved
    property var implementStages: []
    Component.onCompleted: implementStages = Claude.implementStages
    readonly property bool implementStagesValid: implementStages.length >= 2 && implementStages.every(st => st.name.trim() !== "" && st.prompt.trim() !== "")

    function storeImplementStages(stages) {
        page.implementStages = stages;
        Claude.implementStages = stages;
    }

    FormCard.FormHeader {
        title: i18n("Implementing issues with Claude Code")
        visible: Qt.platform.os !== "android"
    }
    FormCard.FormCard {
        visible: Qt.platform.os !== "android"
        FormCard.FormTextDelegate {
            text: i18n("\"Implement…\" on an issue needs FullAccess=true in the service's configuration. Every stage runs in a fresh Claude Code session. "
                       + "The first stage implements; the last one forms the commits and takes before/after screenshots. The stages between review: "
                       + "when one reports findings, the process goes back to the first stage with them.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormSpinBoxDelegate {
            label: i18n("Rounds back to the first stage before asking you")
            from: 1
            to: 50
            value: Claude.implementMaxRounds
            enabled: Claude.enabled
            onValueChanged: if (value !== Claude.implementMaxRounds) Claude.implementMaxRounds = value
        }
        FormCard.FormDelegateSeparator {}
        Repeater {
            model: page.implementStages
            delegate: ColumnLayout {
                id: stageDelegate
                required property var modelData
                required property int index
                readonly property int count: page.implementStages.length
                Layout.fillWidth: true
                spacing: 0

                function update(field, value) {
                    if (page.implementStages[index][field] === value) {
                        return;
                    }
                    page.implementStages[index][field] = value;
                    if (page.implementStagesValid) {
                        Claude.implementStages = page.implementStages;
                    }
                }

                FormCard.FormTextFieldDelegate {
                    Layout.fillWidth: true
                    label: index === 0 ? i18n("Stage %1: implementation", index + 1)
                         : index === count - 1 ? i18n("Stage %1: commits", index + 1)
                         : i18n("Stage %1: review", index + 1)
                    text: stageDelegate.modelData.name
                    enabled: Claude.enabled
                    onTextChanged: stageDelegate.update("name", text)
                }
                FormCard.FormTextAreaDelegate {
                    Layout.fillWidth: true
                    label: i18n("Task of stage %1", index + 1)
                    text: stageDelegate.modelData.prompt
                    maximumLength: 20000
                    enabled: Claude.enabled
                    onTextChanged: stageDelegate.update("prompt", text)
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    Item {
                        Layout.fillWidth: true
                    }
                    QQC2.ToolButton {
                        icon.name: "arrow-up"
                        text: i18n("Move stage %1 up", stageDelegate.index + 1)
                        display: QQC2.AbstractButton.IconOnly
                        enabled: Claude.enabled && stageDelegate.index > 0
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: {
                            const stages = page.implementStages.slice();
                            stages.splice(stageDelegate.index - 1, 0, stages.splice(stageDelegate.index, 1)[0]);
                            page.storeImplementStages(stages);
                        }
                    }
                    QQC2.ToolButton {
                        icon.name: "arrow-down"
                        text: i18n("Move stage %1 down", stageDelegate.index + 1)
                        display: QQC2.AbstractButton.IconOnly
                        enabled: Claude.enabled && stageDelegate.index < stageDelegate.count - 1
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: {
                            const stages = page.implementStages.slice();
                            stages.splice(stageDelegate.index + 1, 0, stages.splice(stageDelegate.index, 1)[0]);
                            page.storeImplementStages(stages);
                        }
                    }
                    QQC2.ToolButton {
                        icon.name: "list-add"
                        text: i18n("Add a review stage after stage %1", stageDelegate.index + 1)
                        display: QQC2.AbstractButton.IconOnly
                        enabled: Claude.enabled && stageDelegate.count < 20 && stageDelegate.index < stageDelegate.count - 1
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: {
                            const stages = page.implementStages.slice();
                            stages.splice(stageDelegate.index + 1, 0, { name: i18n("Review"), prompt: i18n("Review the changes for …") });
                            page.storeImplementStages(stages);
                        }
                    }
                    QQC2.ToolButton {
                        icon.name: "edit-delete"
                        text: i18n("Remove stage %1", stageDelegate.index + 1)
                        display: QQC2.AbstractButton.IconOnly
                        enabled: Claude.enabled && stageDelegate.count > 2
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: {
                            const stages = page.implementStages.slice();
                            stages.splice(stageDelegate.index, 1);
                            page.storeImplementStages(stages);
                        }
                    }
                }
                FormCard.FormDelegateSeparator {}
            }
        }
        FormCard.FormTextDelegate {
            visible: !page.implementStagesValid
            text: i18n("Every stage needs a name and a task; changes are saved once they have one.")
            textItem.wrapMode: Text.Wrap
            textItem.color: Kirigami.Theme.negativeTextColor
        }
        FormCard.FormButtonDelegate {
            visible: JSON.stringify(page.implementStages) !== JSON.stringify(Claude.defaultImplementStages())
            enabled: Claude.enabled
            icon.name: "edit-undo"
            text: i18n("Reset stages to default")
            onClicked: page.storeImplementStages(Claude.defaultImplementStages())
        }
    }

    FormCard.FormHeader {
        title: i18n("Inbox filters")
    }
    FormCard.FormCard {
        Repeater {
            model: InboxFilterModel
            delegate: FormCard.FormButtonDelegate {
                required property var model
                required property string name
                required property string query
                text: name
                description: query
                onClicked: page.stack.push(Qt.createComponent("org.kde.trackberg", "InboxFilterPage"), { filterId: model.id })
            }
        }
        FormCard.FormButtonDelegate {
            text: i18n("Add inbox filter")
            icon.name: "list-add"
            onClicked: {
                const newId = InboxFilterModel.addFilter(i18n("New filter"));
                page.stack.push(Qt.createComponent("org.kde.trackberg", "InboxFilterPage"), { filterId: newId, isNew: true });
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("Buckets")
    }
    FormCard.FormCard {
        Repeater {
            model: BucketModel
            delegate: FormCard.FormButtonDelegate {
                required property var model
                required property string name
                required property var repos
                text: name
                description: i18np("%1 repository", "%1 repositories", repos.length)
                onClicked: page.stack.push(Qt.createComponent("org.kde.trackberg", "BucketPage"), { bucketId: model.id })
            }
        }
        FormCard.FormButtonDelegate {
            text: i18n("Add bucket")
            icon.name: "list-add"
            onClicked: {
                const newId = BucketModel.addBucket(i18n("New bucket"));
                page.stack.push(Qt.createComponent("org.kde.trackberg", "BucketPage"), { bucketId: newId, isNew: true });
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("Views")
    }
    FormCard.FormCard {
        Repeater {
            model: ViewModel
            delegate: FormCard.FormButtonDelegate {
                required property var model
                required property string name
                text: name
                onClicked: page.stack.push(Qt.createComponent("org.kde.trackberg", "ViewPage"), { viewId: model.id })
            }
        }
        FormCard.FormButtonDelegate {
            text: i18n("Add view")
            icon.name: "list-add"
            onClicked: {
                const newId = ViewModel.addView(i18n("New view"));
                page.stack.push(Qt.createComponent("org.kde.trackberg", "ViewPage"), { viewId: newId, isNew: true });
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("People")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            text: i18n("Team, company and partners")
            description: i18np("%1 person assigned", "%1 people assigned", PeopleModel.count)
            onClicked: page.stack.push(Qt.createComponent("org.kde.trackberg", "PeoplePage"))
        }
    }
}
