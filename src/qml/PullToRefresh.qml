// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import org.kde.kirigami as Kirigami

Connections {
    id: root

    property Flickable flickable

    signal triggered()

    target: flickable
    enabled: Kirigami.Settings.isMobile

    function onDragEnded() {
        if (root.flickable.verticalOvershoot < -Kirigami.Units.gridUnit * 4) {
            root.triggered();
        }
    }

    Component.onCompleted: if (enabled && flickable) flickable.boundsBehavior = Flickable.DragOverBounds
}
