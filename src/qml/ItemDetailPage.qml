// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg

Kirigami.ScrollablePage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view

    required property int repoId
    required property int number
    // set when opened from a notification: offers "Done" (button and E), then goes back
    property string threadId
    required property string url
    property string itemTitle
    property var details: ({})
    property string error
    property bool loading: true
    property var localImages: ({})

    function withPlaceholders(markdown) {
        return Markdown.withoutRemoteImages(markdown, localImages, i18nc("placeholder for a remote image, %1 is its description", "Load image: %1", "%1"));
    }

    Connections {
        target: Markdown
        function onImageReady(url, localUrl) {
            const images = Object.assign({}, page.localImages);
            images[url] = localUrl;
            page.localImages = images;
        }
        function onImageFailed(url, error) {
            page.error = i18n("Could not load image: %1", error);
        }
    }

    function openLink(link) {
        if (!link) {
            return;
        }
        const image = Markdown.imageUrl(link);
        if (image) {
            Markdown.fetchImage(image, bodyLabel.width);
        } else {
            Qt.openUrlExternally(link);
        }
    }

    title: details.title || itemTitle || "#" + number

    function dateTime(iso) {
        return iso ? new Date(iso).toLocaleString(Qt.locale(), Locale.ShortFormat) : "";
    }

    Component.onCompleted: Syncer.fetchDetails(repoId, number)

    Connections {
        target: Syncer
        function onDetailsLoaded(repoId, number, details, error) {
            if (repoId !== page.repoId || number !== page.number) {
                return;
            }
            page.details = details;
            page.error = error;
            page.loading = false;
        }
    }

    function markDone() {
        Notifier.markDone([page.threadId]);
        page.stack.pop();
    }

    // a key handler, not an Action shortcut: pages kept for "forward" stay alive and their shortcuts would fire in the inbox
    Keys.onPressed: event => {
        if (event.key === Qt.Key_E && event.modifiers === Qt.NoModifier && page.threadId !== "") {
            page.markDone();
            event.accepted = true;
        }
    }

    actions: [
        Kirigami.Action {
            visible: page.threadId !== ""
            icon.name: "checkmark"
            text: i18n("Done")
            tooltip: i18n("Mark the notification as done and go back (E)")
            onTriggered: page.markDone()
        },
        Kirigami.Action {
            icon.name: "internet-services"
            text: i18n("Open on GitHub")
            onTriggered: Qt.openUrlExternally(page.url)
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: page.loading
            running: visible
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.error !== ""
            type: Kirigami.MessageType.Error
            text: page.error
        }

        Kirigami.Heading {
            Layout.fillWidth: true
            visible: !page.loading
            level: 2
            wrapMode: Text.Wrap
            text: `${page.details.title ?? page.itemTitle} #${page.number}`
        }

        RowLayout {
            Layout.fillWidth: true
            visible: page.details.state !== undefined

            StateBadge {
                Layout.alignment: Qt.AlignTop
                itemState: (page.details.state ?? "").toLowerCase()
                isPr: page.details.reviews !== undefined
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Kirigami.Theme.disabledTextColor
                text: {
                    const parts = [i18n("by %1", page.details.author?.login ?? "ghost"), i18n("opened %1", page.dateTime(page.details.createdAt))];
                    if (page.details.mergedAt) {
                        parts.push(i18n("merged %1", page.dateTime(page.details.mergedAt)));
                    } else if (page.details.closedAt) {
                        parts.push(i18n("closed %1", page.dateTime(page.details.closedAt)));
                    }
                    const assignees = (page.details.assignees?.nodes ?? []).map(a => a.login);
                    if (assignees.length > 0) {
                        parts.push(i18n("assigned to %1", assignees.join(", ")));
                    }
                    return parts.join(" · ");
                }
            }
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: page.details.body !== undefined
            contentItem: Kirigami.SelectableLabel {
                id: bodyLabel
                textFormat: TextEdit.MarkdownText
                wrapMode: Text.Wrap
                text: page.details.body ? page.withPlaceholders(page.details.body) : i18n("*No description provided.*")
                onLinkActivated: link => page.openLink(link)
            }
        }

        Kirigami.Heading {
            visible: (page.details.reviews?.nodes ?? []).length > 0
            level: 3
            text: i18n("Reviews")
        }
        Repeater {
            model: page.details.reviews?.nodes ?? []
            delegate: QQC2.Label {
                required property var modelData
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: `${modelData.author?.login ?? "ghost"} · ${modelData.state} · ${page.dateTime(modelData.submittedAt)}`
            }
        }

        Kirigami.Heading {
            visible: page.details.comments !== undefined
            level: 3
            text: {
                const total = page.details.comments?.totalCount ?? 0;
                const shown = (page.details.comments?.nodes ?? []).length;
                return shown < total ? i18n("Comments (showing %1 of %2)", shown, total) : i18np("%1 comment", "%1 comments", total);
            }
        }
        Repeater {
            model: page.details.comments?.nodes ?? []
            delegate: Kirigami.AbstractCard {
                required property var modelData
                Layout.fillWidth: true
                contentItem: ColumnLayout {
                    QQC2.Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: `${modelData.author?.login ?? "ghost"} · ${page.dateTime(modelData.createdAt)}`
                    }
                    Kirigami.SelectableLabel {
                        Layout.fillWidth: true
                        textFormat: TextEdit.MarkdownText
                        wrapMode: Text.Wrap
                        text: page.withPlaceholders(modelData.body)
                        onLinkActivated: link => page.openLink(link)
                    }
                }
            }
        }
    }
}
