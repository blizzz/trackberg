// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Kirigami's link tooltip moves the app-wide shared ToolTip and never restores its position, so links get their own
Kirigami.SelectableLabel {
    id: label

    Component.onCompleted: contentItem.QQC2.ToolTip.visible = false

    HoverHandler {
        id: linkHover
    }

    QQC2.ToolTip {
        visible: label.hoveredLink !== ""
        text: label.hoveredLink
        delay: Kirigami.Units.toolTipDelay
        x: Math.round(linkHover.point.position.x - implicitWidth / 2)
        y: Math.round(linkHover.point.position.y - implicitHeight - Kirigami.Units.gridUnit)
    }
}
