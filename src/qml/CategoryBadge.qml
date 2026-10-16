// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.trackberg

Rectangle {
    id: badge

    property string login
    property bool isBot
    // team, company or partner; contributors and bots get no badge
    readonly property string category: isBot ? "" : (PeopleModel.categories[login.toLowerCase()] ?? "")

    visible: category !== ""
    implicitWidth: label.implicitWidth + Kirigami.Units.largeSpacing
    implicitHeight: label.implicitHeight + Kirigami.Units.smallSpacing
    radius: height / 2
    color: category === "team" ? Kirigami.Theme.highlightColor : category === "company" ? "#1b7c83" : "#bc4c00"

    QQC2.Label {
        id: label
        anchors.centerIn: parent
        color: "white"
        font.bold: true
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        text: PeopleModel.categoryName(badge.category, false)
    }
}
