// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// logo of the service an account or repository lives on, nothing for GitHub
Item {
    id: badge

    property string host
    // set on highlighted rows, whose background may be dark in a light theme
    property color textColor: Kirigami.Theme.textColor

    visible: host !== "" && host !== "github.com"
    implicitWidth: Kirigami.Units.iconSizes.small
    implicitHeight: implicitWidth
    Accessible.role: Accessible.Graphic
    Accessible.name: host

    // not sized by the image itself: a layout would feed its size back into sourceSize
    Image {
        anchors.fill: parent
        sourceSize: Qt.size(badge.implicitWidth * 2, badge.implicitHeight * 2)
        fillMode: Image.PreserveAspectFit
        source: badge.host === "" || badge.host === "github.com" ? ""
            : badge.host !== "codeberg.org" ? "../logos/forgejo.svg"
            : badge.textColor.hslLightness > 0.5 ? "../logos/codeberg-white.svg" : "../logos/codeberg-blue.svg"
    }
    HoverHandler {
        id: hover
    }
    QQC2.ToolTip.text: host
    QQC2.ToolTip.visible: hover.hovered
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
}
