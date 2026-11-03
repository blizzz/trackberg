// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// AbstractCard never makes its content narrower than the content's implicit width, so the content here has none
Kirigami.AbstractCard {
    default property alias content: column.data

    Layout.fillWidth: true
    Layout.fillHeight: true

    contentItem: Item {
        implicitHeight: column.implicitHeight

        ColumnLayout {
            id: column
            width: parent.width
            spacing: Kirigami.Units.smallSpacing
        }
    }
}
