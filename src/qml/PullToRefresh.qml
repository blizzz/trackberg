// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import org.kde.kirigami as Kirigami

QtObject {
    id: root

    property Flickable flickable

    signal triggered()

    // handlers of a component whose root is Connections are never connected, hence a child
    property Connections connections: Connections {
        target: root.flickable
        enabled: Kirigami.Settings.isMobile

        function onDragEnded() {
            if (root.flickable.verticalOvershoot < -Kirigami.Units.gridUnit * 4) {
                root.triggered();
            }
        }
    }

    Component.onCompleted: if (Kirigami.Settings.isMobile && flickable) flickable.boundsBehavior = Flickable.DragOverBounds
}
