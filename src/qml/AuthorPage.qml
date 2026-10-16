// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg

ItemListPage {
    id: page

    required property string login
    property var user: ({})
    property string error
    property bool loading
    property bool bot
    property bool profileRequested
    property string avatar
    readonly property bool ghost: login === "ghost"
    readonly property string profileUrl: ghost ? "" : bot ? "https://github.com/apps/" + login.replace(/\[bot\]$/, "") : "https://github.com/" + login

    title: login
    kind: ItemListModel.AuthorActivity
    author: login

    Connections {
        target: page.itemModel
        function onLoadedChanged() {
            if (!page.itemModel.loaded || page.profileRequested) {
                return;
            }
            page.profileRequested = true;
            page.bot = page.itemModel.isBot(page.login) || page.login.endsWith("[bot]");
            if (!page.bot && !page.ghost) {
                page.loading = true;
                Syncer.fetchUser(page.login);
            }
        }
    }

    Connections {
        target: Syncer
        function onUserLoaded(login, user, error) {
            if (login !== page.login) {
                return;
            }
            page.user = user;
            page.error = error;
            page.loading = false;
        }
    }

    Connections {
        target: Markdown
        function onImageReady(url, localUrl) {
            if (url === page.user.avatarUrl) {
                page.avatar = localUrl;
            }
        }
        function onImageFailed(url, error) {
            if (url === page.user.avatarUrl) {
                page.error = i18n("Could not load avatar: %1", error);
            }
        }
    }

    actions: [
        Kirigami.Action {
            visible: page.profileUrl !== ""
            icon.name: "internet-services"
            text: i18n("Open on GitHub")
            onTriggered: Qt.openUrlExternally(page.profileUrl)
        }
    ]

    listHeader: Component {
        RowLayout {
            width: ListView.view.width
            spacing: Kirigami.Units.largeSpacing

            Item {
                Layout.margins: Kirigami.Units.largeSpacing
                Layout.alignment: Qt.AlignTop
                visible: !!page.user.avatarUrl
                implicitWidth: Kirigami.Units.gridUnit * 5
                implicitHeight: implicitWidth

                Image {
                    anchors.fill: parent
                    visible: page.avatar !== ""
                    source: page.avatar
                    fillMode: Image.PreserveAspectFit
                }
                QQC2.Button {
                    anchors.centerIn: parent
                    visible: page.avatar === ""
                    text: i18n("Load avatar")
                    onClicked: Markdown.fetchImage(page.user.avatarUrl, parent.width)
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Heading {
                    level: 2
                    text: page.user.name || page.login
                }
                QQC2.Label {
                    visible: !!page.user.name
                    text: page.login
                    color: Kirigami.Theme.disabledTextColor
                }
                QQC2.Label {
                    visible: page.bot || page.ghost
                    text: page.ghost ? i18n("Deleted account") : i18n("Bot account")
                    color: Kirigami.Theme.disabledTextColor
                }
                RowLayout {
                    visible: !page.bot && !page.ghost
                    QQC2.Label {
                        text: i18n("Category:")
                    }
                    QQC2.ComboBox {
                        id: categoryCombo
                        readonly property var categories: ["contributor", "team", "company", "partner"]
                        model: categories.map(c => ({ value: c, text: PeopleModel.categoryName(c, false) }))
                        textRole: "text"
                        valueRole: "value"
                        currentIndex: Math.max(0, categories.indexOf(PeopleModel.categories[page.login.toLowerCase()] ?? "contributor"))
                        onActivated: PeopleModel.setCategory(page.login, currentValue)
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: !!page.user.bio
                    text: page.user.bio ?? ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    text: [page.user.company, page.user.location,
                        page.user.createdAt ? i18n("on GitHub since %1", new Date(page.user.createdAt).toLocaleDateString(Qt.locale(), Locale.ShortFormat)) : ""]
                        .filter(t => !!t).join(" · ")
                    visible: text !== ""
                }
                QQC2.BusyIndicator {
                    visible: page.loading
                    running: visible
                }
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: page.error !== ""
                    type: Kirigami.MessageType.Warning
                    text: page.error
                }
            }
        }
    }
}
