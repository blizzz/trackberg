// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.kde.trackberg

FormCard.FormCardPage {
    id: page

    title: i18n("Accounts")

    Kirigami.PromptDialog {
        id: moveDialog
        parent: page.QQC2.Overlay.overlay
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
        FormCard.FormTextDelegate {
            text: Syncer.keychainError ? i18n("Keychain problem") : Syncer.hasToken ? i18n("Token stored in the keychain") : i18n("No token")
            description: i18n("A fine-grained token with read-only access to public repositories is enough.")
            descriptionItem.wrapMode: Text.Wrap
        }
        FormCard.FormPasswordFieldDelegate {
            id: tokenField
            label: Syncer.hasToken ? i18n("Replace token") : i18n("Personal access token")
            placeholderText: "github_pat_…"
            status: Kirigami.MessageType.Error
            statusMessage: Syncer.keychainError
        }
        FormCard.FormButtonDelegate {
            text: i18n("Save GitHub token")
            icon.name: "document-save"
            trailingLogo.visible: false
            enabled: tokenField.text.trim().length > 0
            onClicked: {
                Syncer.setToken(tokenField.text);
                tokenField.text = "";
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("GitHub notifications")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            text: Notifier.keychainError ? i18n("Keychain problem") : Notifier.hasToken ? i18n("Token stored in the keychain") : i18n("No token")
            description: i18n("GitHub only accepts classic tokens for notifications. Give it only the \"notifications\" scope. It is used for nothing but the notifications API; marking notifications done, muting and unsubscribing are the only changes Trackberg makes on GitHub.")
            descriptionItem.wrapMode: Text.Wrap
        }
        FormCard.FormPasswordFieldDelegate {
            id: notificationsTokenField
            label: Notifier.hasToken ? i18n("Replace token") : i18n("Classic personal access token")
            placeholderText: "ghp_…"
            status: Kirigami.MessageType.Error
            statusMessage: Notifier.keychainError
        }
        FormCard.FormButtonDelegate {
            text: i18n("Save notifications token")
            icon.name: "document-save"
            trailingLogo.visible: false
            enabled: notificationsTokenField.text.trim().length > 0
            onClicked: {
                Notifier.setToken(notificationsTokenField.text);
                notificationsTokenField.text = "";
            }
        }
    }

    FormCard.FormHeader {
        title: i18n("Codeberg and other Forgejo servers")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            text: i18n("Public repositories work without a token. Private ones need a token with read permission for repository, issue and user. Notifications also need write permission for notification, to mark them as read when you are done. Each token is only sent to its own server.")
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
            text: i18n("Save server token")
            icon.name: "document-save"
            trailingLogo.visible: false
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
}
