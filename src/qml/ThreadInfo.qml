// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Login.js" as Login

// title, origin and labels of a notification or item
ColumnLayout {
    id: info

    // a row of InboxModel or SearchModel
    required property var thread
    property bool highlighted
    // in lists that also have items without a notification
    property bool markNotification: false
    // escaped HTML from Inbox::snippet()
    property string snippet
    readonly property color stateColor: thread.known ? badge.stateColor : Kirigami.Theme.disabledTextColor

    signal labelClicked(string label)

    spacing: Kirigami.Units.smallSpacing

    readonly property var reasons: ({
        review_requested: i18nc("notification reason", "Review requested"),
        mention: i18nc("notification reason", "Mentioned"),
        team_mention: i18nc("notification reason", "Team mentioned"),
        assign: i18nc("notification reason", "Assigned"),
        author: i18nc("notification reason", "Author"),
        comment: i18nc("notification reason", "Commented"),
        subscribed: i18nc("notification reason", "Subscribed"),
        manual: i18nc("notification reason", "Manual"),
        state_change: i18nc("notification reason", "State changed"),
        security_alert: i18nc("notification reason", "Security alert"),
        ci_activity: i18nc("notification reason", "CI activity"),
        approval_requested: i18nc("notification reason", "Approval requested"),
        invitation: i18nc("notification reason", "Invitation"),
    })

    readonly property var types: ({
        Release: i18nc("notification subject", "Release"),
        Discussion: i18nc("notification subject", "Discussion"),
        RepositoryDependabotAlertsThread: i18nc("notification subject", "Dependabot"),
        RepositoryAdvisory: i18nc("notification subject", "Advisory"),
        CheckSuite: i18nc("notification subject", "CI"),
        Commit: i18nc("notification subject", "Commit"),
        Repository: i18nc("notification subject", "Repository"),
    })

    function ago(date) {
        const minutes = Math.max(0, Math.round((Date.now() - date.getTime()) / 60000));
        if (minutes < 60) return i18np("%1 minute ago", "%1 minutes ago", minutes);
        const hours = Math.round(minutes / 60);
        if (hours < 48) return i18np("%1 hour ago", "%1 hours ago", hours);
        return i18np("%1 day ago", "%1 days ago", Math.round(hours / 24));
    }

    RowLayout {
        id: titleRow
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Rectangle {
            id: unreadDot
            implicitWidth: Kirigami.Units.smallSpacing * 3
            implicitHeight: implicitWidth
            radius: width / 2
            color: info.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.linkColor
            opacity: info.thread.unread ? 1 : 0
        }
        StateBadge {
            id: badge
            visible: info.thread.known
            itemState: info.thread.itemState
            isPr: info.thread.isPr
        }
        LabelChip {
            id: typeChip
            visible: !info.thread.known && info.types[info.thread.type] !== undefined
            text: info.types[info.thread.type] ?? ""
        }
        // as wide as the title, at most what is left, so the icon follows the text
        QQC2.Label {
            Layout.maximumWidth: titleRow.width - opensIcon.width - titleRow.spacing
                - unreadDot.width - titleRow.spacing
                - (badge.visible ? badge.width + titleRow.spacing : 0)
                - (typeChip.visible ? typeChip.width + titleRow.spacing : 0)
            textFormat: Text.PlainText
            text: info.thread.title || "#" + info.thread.number
            color: info.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
            font.bold: info.thread.unread
            elide: Text.ElideRight
        }
        Kirigami.Icon {
            id: opensIcon
            readonly property bool inApp: info.thread.opensInApp
            source: inApp ? "org.kde.trackberg" : "internet-services"
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
            opacity: inApp ? 1 : 0.6
            HoverHandler {
                id: opensHover
            }
            QQC2.ToolTip.text: opensIcon.inApp ? i18n("A click opens it in Trackberg") : i18n("A click opens it in the browser")
            QQC2.ToolTip.visible: opensHover.hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }
        Item {
            Layout.fillWidth: true
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Kirigami.Icon {
            visible: info.markNotification && info.thread.threadId !== ""
            source: "notifications"
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
            HoverHandler {
                id: notificationHover
            }
            QQC2.ToolTip.text: i18n("In your inbox")
            QQC2.ToolTip.visible: notificationHover.hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }
        CategoryBadge {
            login: info.thread.author
            isBot: info.thread.isBot
        }
        HostBadge {
            host: info.thread.host
            textColor: info.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
        }
        QQC2.Label {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            text: [info.thread.repo + (info.thread.number > 0 ? "#" + info.thread.number : ""),
                   info.reasons[info.thread.reason] ?? info.thread.reason,
                   Login.bare(info.thread.author) + (info.thread.isBot ? " " + i18n("(bot)") : ""),
                   info.ago(info.thread.updated)].filter(s => s.trim() !== "").join(" · ")
            color: info.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
            elide: Text.ElideRight
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: info.snippet !== ""
        textFormat: Text.StyledText
        text: info.snippet
        color: info.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
        font: Kirigami.Theme.smallFont
        elide: Text.ElideRight
    }
    Flow {
        Layout.fillWidth: true
        visible: info.thread.labels.length > 0
        spacing: Kirigami.Units.smallSpacing
        Repeater {
            model: info.thread.labels
            delegate: LabelChip {
                required property string modelData
                text: modelData
                onClicked: info.labelClicked(modelData)
            }
        }
    }
}
