// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg

Kirigami.ScrollablePage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view

    required property var repoIds
    required property var filter
    required property double start
    required property double end
    required property int kind
    property string titlesError
    property bool titlesFetching

    function date(d) {
        return d.toLocaleDateString(Qt.locale(), Locale.ShortFormat);
    }

    function duration(from, to) {
        const h = (to - from) / 3600000;
        return h < 48 ? i18n("%1 h", Math.round(h)) : i18n("%1 d", Math.round(h / 24 * 10) / 10);
    }

    function datesText(item) {
        const parts = [i18n("Opened %1", date(item.created))];
        if (item.isPr && item.firstReview) {
            parts.push(i18n("first review after %1", duration(item.created, item.firstReview)));
        }
        if (!item.isPr) {
            parts.push(item.firstReply ? i18n("first reply after %1", duration(item.created, item.firstReply)) : item.closed ? i18n("closed without reply") : i18n("no reply yet"));
        }
        if (item.merged) {
            parts.push(i18n("merged %1 (after %2)", date(item.merged), duration(item.created, item.merged)));
        } else if (item.closed) {
            parts.push(i18n("closed %1 (after %2)", date(item.closed), duration(item.created, item.closed)));
        }
        return parts.join(" · ");
    }

    ItemListModel {
        id: items
        repoIds: page.repoIds
        filter: page.filter
        start: page.start
        end: page.end
        kind: page.kind
        onLoadedChanged: {
            const missing = missingTitles();
            if (missing.length > 0) {
                page.titlesFetching = true;
                Syncer.fetchTitles(missing);
            }
        }
    }

    Connections {
        target: Syncer
        function onTitlesFetched(error) {
            page.titlesError = error;
            page.titlesFetching = false;
            items.reloadTitles();
        }
    }

    header: Kirigami.InlineMessage {
        visible: page.titlesError !== ""
        type: Kirigami.MessageType.Warning
        position: Kirigami.InlineMessage.Position.Header
        text: i18n("Some titles could not be loaded: %1", page.titlesError)
    }

    ListView {
        id: list
        model: items

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: items.loaded && list.count === 0
            icon.name: "edit-none"
            text: i18n("No items")
        }

        delegate: QQC2.ItemDelegate {
            id: row
            required property var model
            width: ListView.view.width
            onClicked: page.stack.push(Qt.createComponent("org.kde.trackberg", "ItemDetailPage"), {
                repoId: model.repoId,
                number: model.number,
                url: model.url,
                itemTitle: model.title,
            })

            leftPadding: Kirigami.Units.largeSpacing * 2

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.smallSpacing
                width: Kirigami.Units.smallSpacing
                radius: width / 2
                color: badge.stateColor
            }

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                RowLayout {
                    Layout.fillWidth: true
                    StateBadge {
                        id: badge
                        itemState: row.model.merged ? "merged" : row.model.closed ? "closed" : "open"
                        isPr: row.model.isPr
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: row.model.title || (page.titlesFetching ? i18n("#%1 (loading title…)", row.model.number) : "#" + row.model.number)
                        font.bold: true
                        elide: Text.ElideRight
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    text: `#${row.model.number} · ${row.model.repo} · ${row.model.author}` + (row.model.isBot ? " " + i18n("(bot)") : "")
                    color: Kirigami.Theme.disabledTextColor
                    elide: Text.ElideRight
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    text: page.datesText(row.model)
                    font: Kirigami.Theme.smallFont
                    wrapMode: Text.Wrap
                }
                Flow {
                    Layout.fillWidth: true
                    visible: row.model.labels.length > 0
                    spacing: Kirigami.Units.smallSpacing
                    Repeater {
                        model: row.model.labels
                        delegate: Rectangle {
                            required property string modelData
                            implicitWidth: labelText.implicitWidth + Kirigami.Units.largeSpacing
                            implicitHeight: labelText.implicitHeight + Kirigami.Units.smallSpacing
                            radius: height / 2
                            color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.1)
                            QQC2.Label {
                                id: labelText
                                anchors.centerIn: parent
                                text: parent.modelData
                                font: Kirigami.Theme.smallFont
                            }
                        }
                    }
                }
            }
        }
    }
}
