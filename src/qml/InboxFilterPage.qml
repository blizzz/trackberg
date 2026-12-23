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

    required property int filterId
    // added by "Add inbox filter": removed again unless changed
    property bool isNew
    property bool kept
    Component.onDestruction: if (isNew && !kept) InboxFilterModel.removeFilter(filterId)
    readonly property var inboxFilter: InboxFilterModel.get(InboxFilterModel.indexOfId(filterId))
    readonly property string error: InboxFilterModel.errorText(queryField.text)

    title: nameField.text.trim() || inboxFilter.name

    property string storedName: inboxFilter.name ?? ""
    property string storedQuery: inboxFilter.query ?? ""

    // an invalid filter keeps its last valid version
    function save() {
        const name = nameField.text.trim() || inboxFilter.name;
        const query = error === "" ? queryField.text.trim() : storedQuery;
        if (name === storedName && query === storedQuery) {
            return;
        }
        storedName = name;
        storedQuery = query;
        kept = true;
        InboxFilterModel.saveFilter(filterId, name, query);
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextFieldDelegate {
            id: nameField
            label: i18n("Name")
            text: page.inboxFilter.name ?? ""
            onEditingFinished: page.save()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextAreaDelegate {
            id: queryField
            label: i18n("Filter")
            text: page.inboxFilter.query ?? ""
            onEditingFinished: page.save()
        }
        FormCard.FormTextDelegate {
            text: page.error !== "" ? i18n("%1. Until this is fixed, the last valid filter is kept.", page.error)
                : i18n("Like GitHub's notification filters: repo:owner/name, org:, reason: (e.g. review-requested, mention), author:, from:team/company/partner/contributor/bot, label:\"…\", is:pr/issue/release/open/draft/closed/merged/unread (open includes drafts), and plain words for the title. A leading - negates. The same qualifier twice means either; different qualifiers must all match; OR separates alternatives. author:, from:, label: and the state need the item's data: Trackberg fetches it for repositories outside the buckets too, but cannot for private repositories its token cannot read.")
            textItem.wrapMode: Text.Wrap
            textItem.color: page.error !== "" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
        }
        FormCard.FormTextDelegate {
            visible: page.error === ""
            text: i18n("Changes are saved automatically.")
            textItem.color: Kirigami.Theme.disabledTextColor
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormButtonDelegate {
            text: i18n("Delete filter")
            icon.name: "edit-delete"
            onClicked: {
                page.kept = true;
                InboxFilterModel.removeFilter(page.filterId);
                page.stack.pop();
            }
        }
    }
}
