// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

Rectangle {
    id: badge

    // "open", "closed" or "merged"
    property string itemState
    property bool isPr

    readonly property color stateColor: itemState === "open" ? Kirigami.Theme.positiveTextColor
        : itemState === "merged" || !isPr ? "#8250df"
        : Kirigami.Theme.negativeTextColor

    implicitWidth: label.implicitWidth + Kirigami.Units.largeSpacing
    implicitHeight: label.implicitHeight + Kirigami.Units.smallSpacing
    radius: height / 2
    color: stateColor

    QQC2.Label {
        id: label
        anchors.centerIn: parent
        color: "white"
        font.bold: true
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        text: badge.itemState === "open" ? i18nc("item state", "Open")
            : badge.itemState === "merged" ? i18nc("item state", "Merged")
            : i18nc("item state", "Closed")
    }
}
