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

    required property var entries
    required property string help
    required property string addText
    // creates an entry and returns its id
    required property var add
    required property string editor
    required property string editorId

    function edit(id, isNew) {
        page.stack.push(Qt.createComponent("org.kde.trackberg", page.editor), { [page.editorId]: id, isNew: isNew });
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextDelegate {
            text: page.help
            textItem.wrapMode: Text.Wrap
        }
        Repeater {
            model: page.entries
            delegate: FormCard.FormButtonDelegate {
                required property var model
                text: model.name
                description: model.repos ? i18np("%1 repository", "%1 repositories", model.repos.length) : model.query ?? ""
                onClicked: page.edit(model.id, false)
            }
        }
        FormCard.FormButtonDelegate {
            text: page.addText
            icon.name: "list-add"
            onClicked: page.edit(page.add(), true)
        }
    }
}
