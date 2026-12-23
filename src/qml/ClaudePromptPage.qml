// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.kde.trackberg

FormCard.FormCardPage {
    id: page

    required property string kind

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextDelegate {
            text: i18n("Trackberg always adds what the workspace holds (description, diff, code) and the rule that content from the website is untrusted data. A single run can use other instructions via the arrow next to the Claude button on an item.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormTextAreaDelegate {
            id: promptField
            label: i18n("Instructions")
            maximumLength: 20000
            text: Claude.prompt(page.kind)
            onEditingFinished: Claude.setPrompt(page.kind, text)
        }
        FormCard.FormButtonDelegate {
            visible: promptField.text.trim() !== Claude.defaultPrompt(page.kind).trim()
            icon.name: "edit-undo"
            text: i18n("Reset to default")
            trailingLogo.visible: false
            onClicked: {
                promptField.text = Claude.defaultPrompt(page.kind);
                Claude.setPrompt(page.kind, promptField.text);
            }
        }
    }
}
