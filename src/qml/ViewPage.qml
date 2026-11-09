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

    required property int viewId
    // added by "Add view": removed again unless saved
    property bool isNew
    property bool kept
    Component.onDestruction: if (isNew && !kept) ViewModel.removeView(viewId)
    readonly property var view: ViewModel.get(ViewModel.indexOfId(viewId))

    title: view.name ?? ""

    readonly property var categories: ["team", "company", "partner", "contributor"]

    function split(text) {
        return text.split(/[\s,]+/).filter(s => s.length > 0);
    }

    function save() {
        ViewModel.saveView(viewId, {
            name: nameField.text.trim() || view.name,
            hideBots: botsSwitch.checked,
            hideDrafts: draftsSwitch.checked,
            excludedAuthors: split(authorsField.text).map(s => s.replace(/^@/, "")),
            includeLabels: includeField.text.split(",").map(s => s.trim()).filter(s => s.length > 0),
            excludeLabels: excludeField.text.split(",").map(s => s.trim()).filter(s => s.length > 0),
            hiddenCategories: page.categories.filter((c, i) => categorySwitches.itemAt(i).checked),
        });
        page.kept = true;
        page.stack.pop();
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextFieldDelegate {
            id: nameField
            label: i18n("Name")
            text: page.view.name ?? ""
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormSwitchDelegate {
            id: botsSwitch
            text: i18n("Hide bots")
            description: i18n("Authors that GitHub marks as bots, or whose login ends in [bot]")
            checked: page.view.hideBots ?? false
        }
        FormCard.FormSwitchDelegate {
            id: draftsSwitch
            text: i18n("Hide draft pull requests")
            description: i18n("Pull requests that are drafts now, in all periods, since GitHub only tells the current draft state")
            checked: page.view.hideDrafts ?? false
        }
        Repeater {
            id: categorySwitches
            model: page.categories
            delegate: FormCard.FormSwitchDelegate {
                required property string modelData
                text: i18n("Hide %1", PeopleModel.categoryName(modelData))
                description: modelData === "contributor" ? i18n("Everyone not assigned under Settings → People or on an author's page") : ""
                checked: (page.view.hiddenCategories ?? []).includes(modelData)
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextAreaDelegate {
            id: authorsField
            label: i18n("Excluded authors (logins, separated by spaces, commas or new lines)")
            text: (page.view.excludedAuthors ?? []).join("\n")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: includeField
            label: i18n("Only items with any of these labels (comma separated)")
            text: (page.view.includeLabels ?? []).join(", ")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: excludeField
            label: i18n("Hide items with any of these labels (comma separated)")
            text: (page.view.excludeLabels ?? []).join(", ")
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormButtonDelegate {
            text: i18n("Save")
            icon.name: "document-save"
            onClicked: page.save()
        }
        FormCard.FormButtonDelegate {
            text: i18n("Delete view")
            icon.name: "edit-delete"
            onClicked: {
                page.kept = true;
                ViewModel.removeView(page.viewId);
                page.stack.pop();
            }
        }
    }
}
