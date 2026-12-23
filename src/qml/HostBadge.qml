// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// logo of the service an account or repository lives on, nothing for GitHub
Image {
    id: badge

    property string host
    // set on highlighted rows, whose background may be dark in a light theme
    property color textColor: Kirigami.Theme.textColor

    visible: host !== "" && host !== "github.com"
    width: Kirigami.Units.iconSizes.small
    height: width
    sourceSize: Qt.size(width * 2, height * 2)
    fillMode: Image.PreserveAspectFit
    source: !visible ? "" : host !== "codeberg.org" ? "../logos/forgejo.svg"
        : textColor.hslLightness > 0.5 ? "../logos/codeberg-white.svg" : "../logos/codeberg-blue.svg"
    Accessible.role: Accessible.Graphic
    Accessible.name: host

    HoverHandler {
        id: hover
    }
    QQC2.ToolTip.text: host
    QQC2.ToolTip.visible: hover.hovered
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
