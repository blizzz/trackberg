// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

Rectangle {
    id: chip

    property string text
    // 0 = not filtered, 1 = required, -1 = excluded
    property int filterState: 0

    signal clicked()

    implicitWidth: label.implicitWidth + Kirigami.Units.largeSpacing
    implicitHeight: label.implicitHeight + Kirigami.Units.smallSpacing
    radius: height / 2
    color: filterState === 1 ? Kirigami.Theme.highlightColor
        : filterState === -1 ? Kirigami.Theme.negativeBackgroundColor
        : Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.1)

    QQC2.Label {
        id: label
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: chip.text
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.strikeout: chip.filterState === -1
        color: chip.filterState === 1 ? Kirigami.Theme.highlightedTextColor
            : chip.filterState === -1 ? Kirigami.Theme.negativeTextColor
            : Kirigami.Theme.textColor
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: chip.clicked()
    }
}
