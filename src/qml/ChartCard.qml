// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.quickcharts as Charts
import org.kde.quickcharts.controls as ChartsControls

Kirigami.AbstractCard {
    id: card

    property string title
    property var model
    // [{ role: "issuesOpened", name: "Opened", color: "#..." }]
    property var series: []
    property bool line: false
    property var formatValue: v => Math.round(v).toLocaleString(Qt.locale(), "f", 0)

    Layout.fillWidth: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.Heading {
            level: 3
            text: card.title
        }

        ChartsControls.Legend {
            Layout.fillWidth: true
            chart: chartLoader.item
            formatValue: () => ""
        }

        Item {
            id: plot
            Layout.fillWidth: true
            Layout.preferredHeight: Kirigami.Units.gridUnit * 12
            Layout.topMargin: Kirigami.Units.largeSpacing
            readonly property real axisWidth: Kirigami.Units.gridUnit * 3

            Repeater {
                model: 5
                delegate: Item {
                    required property int index
                    width: plot.width
                    y: chartLoader.height * (1 - index / 4)

                    Rectangle {
                        x: plot.axisWidth
                        width: parent.width - plot.axisWidth
                        height: 1
                        color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.15)
                    }
                    QQC2.Label {
                        width: plot.axisWidth - Kirigami.Units.smallSpacing
                        anchors.verticalCenter: parent.top
                        horizontalAlignment: Text.AlignRight
                        font: Kirigami.Theme.smallFont
                        text: card.formatValue(card.yMax * parent.index / 4)
                    }
                }
            }

            Loader {
                id: chartLoader
                x: plot.axisWidth
                width: plot.width - plot.axisWidth
                height: plot.height - xLabels.height
                sourceComponent: card.line ? lineChart : barChart
            }

            MouseArea {
                id: hoverArea
                x: chartLoader.x
                width: chartLoader.width
                height: chartLoader.height
                hoverEnabled: true
                acceptedButtons: Qt.NoButton

                readonly property int index: {
                    if (!containsMouse || card.count === 0) {
                        return -1;
                    }
                    const i = card.line ? Math.round(mouseX / width * (card.count - 1)) : Math.floor(mouseX / width * card.count);
                    return Math.max(0, Math.min(card.count - 1, i));
                }

                Rectangle {
                    visible: hoverArea.index >= 0
                    x: card.line ? hoverArea.index * hoverArea.width / Math.max(card.count - 1, 1) : hoverArea.index * hoverArea.width / card.count
                    width: card.line ? 1 : hoverArea.width / card.count
                    height: hoverArea.height
                    color: Kirigami.Theme.highlightColor
                    opacity: card.line ? 0.8 : 0.2
                }

                QQC2.ToolTip {
                    visible: hoverArea.index >= 0
                    delay: 0
                    x: hoverArea.mouseX > hoverArea.width / 2 ? hoverArea.mouseX - implicitWidth - Kirigami.Units.gridUnit : hoverArea.mouseX + Kirigami.Units.gridUnit
                    y: hoverArea.mouseY
                    text: {
                        if (hoverArea.index < 0) {
                            return "";
                        }
                        const row = card.model.row(hoverArea.index);
                        const lines = card.series.map(s => `<font color="${s.color}">■</font> ${s.name}: <b>${card.formatValue(row[s.role])}</b>`);
                        const period = card.model.monthly ? row.label : i18n("Week of %1", row.label);
                        return `<b>${period}</b><br>` + lines.join("<br>");
                    }
                }
            }

            ChartsControls.AxisLabels {
                id: xLabels
                x: plot.axisWidth
                width: plot.width - plot.axisWidth
                height: Kirigami.Units.gridUnit * 1.5
                anchors.bottom: plot.bottom
                direction: ChartsControls.AxisLabels.HorizontalLeftRight
                constrainToBounds: true
                delegate: QQC2.Label {
                    text: ChartsControls.AxisLabels.label
                    font: Kirigami.Theme.smallFont
                }
                source: Charts.ModelSource {
                    model: card.model
                    roleName: "axisLabel"
                }
            }
        }
    }

    Component {
        id: modelSource
        Charts.ModelSource {}
    }

    readonly property var valueSources: series.map(s => modelSource.createObject(card, { model: card.model, roleName: s.role }))
    readonly property int count: {
        card.model.summary;
        return card.model.rowCount();
    }
    readonly property real maxValue: {
        card.model.summary;
        return card.model.maxOf(series.map(s => s.role));
    }
    // round up to a 1/2/5 step so the four grid lines get even labels
    readonly property real yMax: {
        const step = Math.max(maxValue / 4, 1);
        const magnitude = Math.pow(10, Math.floor(Math.log10(step)));
        const nice = [1, 2, 5, 10].find(m => m * magnitude >= step);
        return nice * magnitude * 4;
    }
    readonly property var names: series.map(s => s.name)
    readonly property var colors: series.map(s => s.color)

    Component {
        id: barChart
        Charts.BarChart {
            yRange.from: 0
            yRange.to: card.yMax
            yRange.automatic: false
            spacing: 1
            valueSources: card.valueSources
            nameSource: Charts.ArraySource { array: card.names }
            colorSource: Charts.ArraySource { array: card.colors }
        }
    }

    Component {
        id: lineChart
        Charts.LineChart {
            yRange.from: 0
            yRange.to: card.yMax
            yRange.automatic: false
            lineWidth: 2
            fillOpacity: 0.1
            valueSources: card.valueSources
            nameSource: Charts.ArraySource { array: card.names }
            colorSource: Charts.ArraySource { array: card.colors }
        }
    }
}
