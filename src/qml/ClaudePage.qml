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

    title: i18n("Claude Code")

    function moveStage(from, to) {
        const stages = Claude.implementStages.slice();
        stages.splice(to, 0, stages.splice(from, 1)[0]);
        Claude.implementStages = stages;
    }

    function openStage(index) {
        page.stack.push(Qt.createComponent("org.kde.trackberg", "ClaudeStagePage"), { index: index });
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormSwitchDelegate {
            text: i18n("Analyse issues and review pull requests with Claude Code")
            checked: Claude.enabled
            onToggled: Claude.enabled = checked
        }
        FormCard.FormTextDelegate {
            text: i18n("Claude Code runs as another local account through the trackberg-claude service (see the README). Trackberg sends it the item's text and, for private repositories, the changed files; it never gets a GitHub token. Results stay in Trackberg.")
            textItem.wrapMode: Text.Wrap
        }
    }

    FormCard.FormHeader {
        visible: Claude.enabled
        title: i18n("Connection")
    }
    FormCard.FormCard {
        visible: Claude.enabled
        FormCard.FormTextFieldDelegate {
            label: i18n("Account running Claude Code (user name or uid)")
            text: Claude.account
            onEditingFinished: Claude.account = text
        }
        FormCard.FormTextFieldDelegate {
            label: i18n("Socket name")
            text: Claude.socketName
            onEditingFinished: Claude.socketName = text
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            text: Claude.checking ? i18n("Checking…") : i18n("Check setup")
            icon.name: "system-search"
            trailingLogo.visible: false
            enabled: !Claude.checking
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

    FormCard.FormHeader {
        visible: Claude.enabled
        title: i18n("Instructions")
    }
    FormCard.FormCard {
        visible: Claude.enabled
        Repeater {
            model: [
                { kind: "analyze", label: i18n("Issue analyses") },
                { kind: "review", label: i18n("Pull request reviews") }
            ]
            delegate: FormCard.FormButtonDelegate {
                required property var modelData
                text: modelData.label
                description: (Claude.implementStages, Claude.customPrompt(modelData.kind)) ? i18n("Customized") : i18n("Default")
                onClicked: page.stack.push(Qt.createComponent("org.kde.trackberg", "ClaudePromptPage"), { kind: modelData.kind, title: modelData.label })
            }
        }
    }

    FormCard.FormHeader {
        visible: Claude.enabled
        title: i18n("Implementing issues")
    }
    FormCard.FormCard {
        visible: Claude.enabled
        FormCard.FormTextDelegate {
            text: i18n("\"Implement…\" on an issue needs FullAccess=true in the service's configuration. Every stage runs in a fresh Claude Code session. The first stage implements; the last one forms the commits and takes before/after screenshots. The stages between review: when one reports findings, the process goes back to the first stage with them.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormSpinBoxDelegate {
            label: i18n("Rounds back to the first stage before asking you")
            from: 1
            to: 50
            value: Claude.implementMaxRounds
            onValueChanged: if (value !== Claude.implementMaxRounds) Claude.implementMaxRounds = value
        }
        FormCard.FormDelegateSeparator {}
        Repeater {
            id: stageRepeater
            model: Claude.implementStages
            delegate: FormCard.FormButtonDelegate {
                id: stageDelegate
                required property var modelData
                required property int index
                text: i18nc("number and name of a stage", "%1. %2", index + 1, modelData.name)
                description: index === 0 ? i18n("Implementation") : index === stageRepeater.count - 1 ? i18n("Commits") : i18n("Review")
                onClicked: page.openStage(index)
                trailing: RowLayout {
                    spacing: 0
                    QQC2.ToolButton {
                        icon.name: "arrow-up"
                        text: i18n("Move stage %1 up", stageDelegate.index + 1)
                        display: QQC2.AbstractButton.IconOnly
                        enabled: stageDelegate.index > 0
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        onClicked: page.moveStage(stageDelegate.index, stageDelegate.index - 1)
                    }
                    QQC2.ToolButton {
                        icon.name: "arrow-down"
                        text: i18n("Move stage %1 down", stageDelegate.index + 1)
                        display: QQC2.AbstractButton.IconOnly
                        enabled: stageDelegate.index < stageRepeater.count - 1
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        onClicked: page.moveStage(stageDelegate.index, stageDelegate.index + 1)
                    }
                }
            }
        }
        FormCard.FormButtonDelegate {
            text: i18n("Add review stage")
            icon.name: "list-add"
            enabled: stageRepeater.count < 20
            onClicked: {
                const stages = Claude.implementStages.slice();
                const index = stages.length - 1;
                stages.splice(index, 0, { name: i18n("Review"), prompt: i18n("Review the changes for …") });
                Claude.implementStages = stages;
                page.openStage(index);
            }
        }
        FormCard.FormButtonDelegate {
            visible: JSON.stringify(Claude.implementStages) !== JSON.stringify(Claude.defaultImplementStages())
            icon.name: "edit-undo"
            text: i18n("Reset stages to default")
            trailingLogo.visible: false
            onClicked: Claude.implementStages = Claude.defaultImplementStages()
        }
    }
}
