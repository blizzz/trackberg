// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts

RowLayout {
    id: bar

    property int rangeIndex: 3
    property string customFrom
    property string customTo
    property bool monthly

    readonly property var ranges: [
        { text: i18n("Last 4 weeks"), days: 28 },
        { text: i18n("Last 12 weeks"), days: 84 },
        { text: i18n("Last 6 months"), days: 182 },
        { text: i18n("Last 12 months"), days: 365 },
        { text: i18n("Last 2 years"), days: 730 },
        { text: i18n("Last 5 years"), days: 1826 },
        { text: i18n("Custom"), days: -1 },
    ]
    readonly property bool custom: ranges[rangeIndex].days < 0
    // the app runs for days (closing only hides the window), so the range must move with the date
    property double now: Date.now()
    readonly property var customStart: parseDate(customFrom) ?? new Date(now)
    readonly property var customEnd: parseDate(customTo) ?? new Date(now)
    // dates entered the wrong way round still give a range
    readonly property var from: custom ? new Date(Math.min(customStart.getTime(), customEnd.getTime())) : new Date(now - ranges[rangeIndex].days * 86400000)
    readonly property var to: custom ? new Date(Math.max(customStart.getTime(), customEnd.getTime())) : new Date(now)

    Timer {
        interval: 600000
        running: true
        repeat: true
        onTriggered: {
            if (new Date().toISOString().slice(0, 10) !== new Date(bar.now).toISOString().slice(0, 10)) {
                bar.now = Date.now();
            }
        }
    }

    function isoDate(d) {
        return Qt.formatDate(d, "yyyy-MM-dd");
    }
    function parseDate(text) {
        const d = new Date(text + "T00:00:00Z");
        return isNaN(d.getTime()) ? null : d;
    }

    QQC2.ComboBox {
        model: bar.ranges
        textRole: "text"
        currentIndex: bar.rangeIndex
        onActivated: index => bar.rangeIndex = index
    }
    QQC2.TextField {
        visible: bar.custom
        placeholderText: "YYYY-MM-DD"
        text: bar.customFrom
        inputMask: "9999-99-99"
        onEditingFinished: {
            if (bar.parseDate(text)) {
                bar.customFrom = text;
            } else {
                text = Qt.binding(() => bar.customFrom);
            }
        }
    }
    QQC2.TextField {
        visible: bar.custom
        placeholderText: "YYYY-MM-DD"
        text: bar.customTo
        inputMask: "9999-99-99"
        onEditingFinished: {
            if (bar.parseDate(text)) {
                bar.customTo = text;
            } else {
                text = Qt.binding(() => bar.customTo);
            }
        }
    }
    QQC2.ComboBox {
        model: [i18n("Weekly"), i18n("Monthly")]
        currentIndex: bar.monthly ? 1 : 0
        onActivated: index => bar.monthly = index === 1
    }
}
