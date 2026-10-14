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
    property bool clickable: false

    signal barClicked(int period, int series)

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

                // KQuickCharts does not recompute the bars/lines when only the y range changes
                Connections {
                    target: chartLoader.item?.yRange ?? null
                    function onRangeChanged() { chartLoader.item.dataChanged(); }
                }
            }

            MouseArea {
                id: hoverArea
                x: chartLoader.x
                width: chartLoader.width
                height: chartLoader.height
                hoverEnabled: true
                acceptedButtons: card.clickable ? Qt.LeftButton : Qt.NoButton
                cursorShape: card.clickable ? Qt.PointingHandCursor : Qt.ArrowCursor

                readonly property bool perBar: card.clickable && !card.line
                readonly property int barCount: card.count * card.series.length
                readonly property int barIndex: perBar && containsMouse && barCount > 0 ? Math.max(0, Math.min(barCount - 1, Math.floor(mouseX / width * barCount))) : -1
                // bars: the bar under the cursor; lines: the line closest to the cursor vertically
                readonly property int seriesIndex: {
                    if (barIndex >= 0) {
                        return barIndex % card.series.length;
                    }
                    if (!card.clickable || !card.line || index < 0) {
                        return -1;
                    }
                    const row = card.model.row(index);
                    let best = -1;
                    let distance = Infinity;
                    card.series.forEach((s, i) => {
                        const d = Math.abs(mouseY - height * (1 - row[s.role] / card.yMax));
                        if (d < distance) {
                            distance = d;
                            best = i;
                        }
                    });
                    return best;
                }
                readonly property int index: {
                    if (!containsMouse || card.count === 0) {
                        return -1;
                    }
                    if (barIndex >= 0) {
                        return Math.floor(barIndex / card.series.length);
                    }
                    const i = card.line ? Math.round(mouseX / width * (card.count - 1)) : Math.floor(mouseX / width * card.count);
                    return Math.max(0, Math.min(card.count - 1, i));
                }

                onClicked: if (seriesIndex >= 0) card.barClicked(index, seriesIndex)

                Rectangle {
                    visible: hoverArea.index >= 0
                    x: hoverArea.barIndex >= 0 ? hoverArea.barIndex * hoverArea.width / hoverArea.barCount
                     : card.line ? hoverArea.index * hoverArea.width / Math.max(card.count - 1, 1) : hoverArea.index * hoverArea.width / card.count
                    width: hoverArea.barIndex >= 0 ? hoverArea.width / hoverArea.barCount : card.line ? 1 : hoverArea.width / card.count
                    height: hoverArea.height
                    color: Kirigami.Theme.highlightColor
                    opacity: card.line ? 0.8 : 0.2
                }

                Rectangle {
                    readonly property real value: hoverArea.seriesIndex >= 0 && card.line ? card.model.row(hoverArea.index)[card.series[hoverArea.seriesIndex].role] : 0
                    visible: card.clickable && card.line && hoverArea.seriesIndex >= 0
                    width: Kirigami.Units.smallSpacing * 3
                    height: width
                    radius: width / 2
                    color: visible ? card.series[hoverArea.seriesIndex].color : "transparent"
                    border.color: Kirigami.Theme.backgroundColor
                    border.width: 2
                    x: hoverArea.index * hoverArea.width / Math.max(card.count - 1, 1) - width / 2
                    y: hoverArea.height * (1 - value / card.yMax) - height / 2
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
                        const lines = card.series.map((s, i) => {
                            const line = `<font color="${s.color}">■</font> ${s.name}: <b>${card.formatValue(row[s.role])}</b>`;
                            return i === hoverArea.seriesIndex ? `<u>${line}</u>` : line;
                        });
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
                // AxisLabels rebuilds all labels on every data change; ArraySource only signals real changes
                source: Charts.ArraySource {
                    array: {
                        card.model.summary;
                        return Array.from({ length: card.count }, (_, i) => card.model.row(i).axisLabel);
                    }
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
