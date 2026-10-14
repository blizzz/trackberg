// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

QQC2.Label {
    property int count
    property bool highlighted

    visible: count > 0
    text: count
    font: Kirigami.Theme.smallFont
    color: highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
}
