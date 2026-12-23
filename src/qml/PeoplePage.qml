// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.kde.trackberg

FormCard.FormCardPage {
    id: page

    property string message

    title: i18n("People")

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextDelegate {
            text: i18n("Everyone not listed here counts as an outside contributor, bots are detected automatically. A category applies to all items of a person, including older ones.")
            textItem.wrapMode: Text.Wrap
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextAreaDelegate {
            id: loginsField
            label: i18n("Logins, other than GitHub as name@codeberg.org (separated by spaces, commas or new lines)")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormComboBoxDelegate {
            id: categoryCombo
            text: i18n("Category")
            textRole: "text"
            valueRole: "value"
            currentIndex: 0
            model: ["team", "company", "partner"].map(c => ({ value: c, text: PeopleModel.categoryName(c) }))
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            text: i18n("Add")
            icon.name: "list-add"
            enabled: loginsField.text.trim() !== ""
            onClicked: {
                const n = PeopleModel.addMany(loginsField.text, categoryCombo.currentValue);
                page.message = i18np("%1 person added", "%1 people added", n);
                loginsField.text = "";
            }
        }
        FormCard.FormTextDelegate {
            visible: page.message !== ""
            text: page.message
        }
    }

    FormCard.FormHeader {
        visible: PeopleModel.count > 0
        title: i18np("%1 person", "%1 people", PeopleModel.count)
    }
    FormCard.FormCard {
        visible: PeopleModel.count > 0
        Repeater {
            model: PeopleModel
            delegate: FormCard.FormTextDelegate {
                id: personDelegate
                required property string login
                required property string category
                text: login
                textItem.textFormat: Text.PlainText
                description: PeopleModel.categoryName(category, false)
                trailing: QQC2.ToolButton {
                    icon.name: "edit-delete"
                    text: i18n("Remove")
                    display: QQC2.AbstractButton.IconOnly
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    onClicked: PeopleModel.setCategory(personDelegate.login, "")
                }
            }
        }
    }
}
