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

    required property int index
    readonly property bool valid: nameField.text.trim() !== "" && promptField.text.trim() !== ""

    title: i18n("Stage %1", index + 1)

    Component.onCompleted: {
        const stage = Claude.implementStages[index];
        nameField.text = stage.name;
        promptField.text = stage.prompt;
        loaded = true;
    }
    property bool loaded: false

    function store() {
        if (loaded && valid) {
            Claude.implementStages = Claude.implementStages.map((stage, i) => i === index ? { name: nameField.text, prompt: promptField.text } : stage);
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextFieldDelegate {
            id: nameField
            label: i18n("Name")
            maximumLength: 100
            onTextChanged: page.store()
        }
        FormCard.FormTextAreaDelegate {
            id: promptField
            label: i18n("Task")
            maximumLength: 20000
            onTextChanged: page.store()
        }
        FormCard.FormTextDelegate {
            text: page.valid ? i18n("Changes are saved automatically.") : i18n("Every stage needs a name and a task; changes are saved once it has both.")
            textItem.wrapMode: Text.Wrap
            textItem.color: page.valid ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.negativeTextColor
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormButtonDelegate {
            text: i18n("Remove stage")
            icon.name: "edit-delete"
            trailingLogo.visible: false
            enabled: Claude.implementStages.length > 2
            onClicked: {
                page.loaded = false;
                Claude.implementStages = Claude.implementStages.filter((stage, i) => i !== page.index);
                page.stack.pop();
            }
        }
    }
}
