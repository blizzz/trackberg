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
    readonly property bool keychainProblem: Syncer.keychainError !== "" || Notifier.keychainError !== "" || Syncer.forgejoKeychainError !== ""

    title: i18n("Settings")

    function open(name, props) {
        page.stack.push(Qt.createComponent("org.kde.trackberg", name), props ?? {});
    }

    FormCard.FormHeader {
        title: i18n("Repositories and people")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            text: i18n("Buckets")
            icon.name: "folder"
            description: i18np("%1 group of repositories", "%1 groups of repositories", BucketModel.count)
            onClicked: page.open("SettingsListPage", {
                title: text,
                entries: BucketModel,
                help: i18n("A bucket is a group of repositories whose statistics and notifications are shown together."),
                addText: i18n("Add bucket"),
                add: () => BucketModel.addBucket(i18n("New bucket")),
                editor: "BucketPage",
                editorId: "bucketId"
            })
        }
        FormCard.FormButtonDelegate {
            text: i18n("Views")
            icon.name: "view-visible"
            description: i18np("%1 saved filter for statistics", "%1 saved filters for statistics", ViewModel.count)
            onClicked: page.open("SettingsListPage", {
                title: text,
                entries: ViewModel,
                help: i18n("A view limits any bucket or repository to certain authors, labels or items."),
                addText: i18n("Add view"),
                add: () => ViewModel.addView(i18n("New view")),
                editor: "ViewPage",
                editorId: "viewId"
            })
        }
        FormCard.FormButtonDelegate {
            text: i18n("Inbox filters")
            icon.name: "view-filter"
            description: i18np("%1 saved filter for notifications", "%1 saved filters for notifications", InboxFilterModel.count)
            onClicked: page.open("SettingsListPage", {
                title: text,
                entries: InboxFilterModel,
                help: i18n("An inbox filter shows only matching notifications."),
                addText: i18n("Add inbox filter"),
                add: () => InboxFilterModel.addFilter(i18n("New filter")),
                editor: "InboxFilterPage",
                editorId: "filterId"
            })
        }
        FormCard.FormButtonDelegate {
            text: i18n("People")
            icon.name: "system-users"
            description: i18np("%1 person assigned to team, company or partners", "%1 people assigned to team, company or partners", PeopleModel.count)
            onClicked: page.open("PeoplePage")
        }
    }

    FormCard.FormHeader {
        title: i18n("Connections")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            text: i18n("Accounts")
            icon.name: page.keychainProblem ? "dialog-warning" : "dialog-password"
            description: page.keychainProblem ? i18n("Keychain problem, open for details")
                : [Syncer.hasToken ? i18n("GitHub: token stored") : i18n("GitHub: no token"),
                   Notifier.hasToken ? i18n("GitHub notifications: token stored") : i18n("GitHub notifications: no token")]
                  .concat(Syncer.forgejoHosts.map(h => h.hasToken ? i18n("%1: token stored", h.host) : i18n("%1: no token", h.host))).join("\n")
            descriptionItem.color: page.keychainProblem ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
            onClicked: page.open("AccountsPage")
        }
        FormCard.FormButtonDelegate {
            visible: Qt.platform.os !== "android"
            text: i18n("Claude Code")
            icon.name: "code-context"
            description: Claude.enabled ? i18n("On") : i18n("Off")
            onClicked: page.open("ClaudePage")
        }
    }

    FormCard.FormHeader {
        title: i18n("Synchronisation")
    }
    FormCard.FormCard {
        FormCard.FormSpinBoxDelegate {
            label: i18n("Update repositories every (minutes)")
            from: 1
            to: 1440
            value: Syncer.intervalMinutes
            onValueChanged: Syncer.intervalMinutes = value
        }
    }
}
