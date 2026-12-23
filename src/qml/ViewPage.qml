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
    // added by "Add view": removed again unless changed
    property bool isNew
    property bool kept
    Component.onDestruction: if (isNew && !kept) ViewModel.removeView(viewId)
    readonly property var view: ViewModel.get(ViewModel.indexOfId(viewId))

    title: nameField.text.trim() || view.name

    property string stored
    Component.onCompleted: stored = JSON.stringify(current())

    readonly property var categories: ["team", "company", "partner", "contributor"]

    function split(text) {
        return text.split(/[\s,]+/).filter(s => s.length > 0);
    }

    function current() {
        return {
            name: nameField.text.trim() || view.name,
            hideBots: botsSwitch.checked,
            hideDrafts: draftsSwitch.checked,
            excludedAuthors: split(authorsField.text).map(s => s.replace(/^@/, "")),
            includeLabels: includeField.text.split(",").map(s => s.trim()).filter(s => s.length > 0),
            excludeLabels: excludeField.text.split(",").map(s => s.trim()).filter(s => s.length > 0),
            hiddenCategories: page.categories.filter((c, i) => categorySwitches.itemAt(i).checked),
        };
    }

    function save() {
        const view = current();
        const json = JSON.stringify(view);
        if (json === stored) {
            return;
        }
        stored = json;
        kept = true;
        ViewModel.saveView(viewId, view);
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextFieldDelegate {
            id: nameField
            label: i18n("Name")
            text: page.view.name ?? ""
            onEditingFinished: page.save()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormSwitchDelegate {
            id: botsSwitch
            text: i18n("Hide bots")
            description: i18n("Authors that GitHub marks as bots, or whose login ends in [bot]")
            checked: page.view.hideBots ?? false
            onToggled: page.save()
        }
        FormCard.FormSwitchDelegate {
            id: draftsSwitch
            text: i18n("Hide draft pull requests")
            description: i18n("Pull requests that are drafts now, in all periods, since GitHub only tells the current draft state")
            checked: page.view.hideDrafts ?? false
            onToggled: page.save()
        }
        Repeater {
            id: categorySwitches
            model: page.categories
            delegate: FormCard.FormSwitchDelegate {
                required property string modelData
                text: i18n("Hide %1", PeopleModel.categoryName(modelData))
                description: modelData === "contributor" ? i18n("Everyone not assigned under Settings → People or on an author's page") : ""
                checked: (page.view.hiddenCategories ?? []).includes(modelData)
                onToggled: page.save()
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextAreaDelegate {
            id: authorsField
            label: i18n("Excluded authors (logins, separated by spaces, commas or new lines)")
            text: (page.view.excludedAuthors ?? []).join("\n")
            onEditingFinished: page.save()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: includeField
            label: i18n("Only items with any of these labels (comma separated)")
            text: (page.view.includeLabels ?? []).join(", ")
            onEditingFinished: page.save()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: excludeField
            label: i18n("Hide items with any of these labels (comma separated)")
            text: (page.view.excludeLabels ?? []).join(", ")
            onEditingFinished: page.save()
        }
        FormCard.FormTextDelegate {
            text: i18n("Changes are saved automatically.")
            textItem.color: Kirigami.Theme.disabledTextColor
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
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
