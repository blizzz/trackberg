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
    // [{ role: "issuesOpened", name: "Opened", color: "#..." }]; a series with `line: true` is drawn as a line over the bars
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

        RowLayout {
            Layout.fillWidth: true
            ChartsControls.Legend {
                Layout.fillWidth: !card.mixed
                chart: chartLoader.item
                formatValue: () => ""
            }
            ChartsControls.Legend {
                visible: card.mixed
                chart: overlayLoader.item
                formatValue: () => ""
            }
            Item {
                visible: card.mixed
                Layout.fillWidth: true
            }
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

            // line series over bars: inset by half a period so point i sits over the centre of bar group i
            Loader {
                id: overlayLoader
                active: card.mixed
                x: chartLoader.x + card.slot / 2
                width: chartLoader.width - card.slot
                height: chartLoader.height
                sourceComponent: lineChart

                Connections {
                    target: overlayLoader.item?.yRange ?? null
                    function onRangeChanged() { overlayLoader.item.dataChanged(); }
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
                readonly property int barCount: card.count * card.barIndices.length
                readonly property int barIndex: perBar && containsMouse && barCount > 0 ? Math.max(0, Math.min(barCount - 1, Math.floor(mouseX / width * barCount))) : -1
                readonly property int index: {
                    if (!containsMouse || card.count === 0) {
                        return -1;
                    }
                    const i = card.line ? Math.round(mouseX / width * (card.count - 1)) : Math.floor(mouseX / width * card.count);
                    return Math.max(0, Math.min(card.count - 1, i));
                }
                // the line closest to the cursor vertically (lines only, or within reach over bars), else the bar under the cursor
                readonly property int seriesIndex: {
                    if (!card.clickable || index < 0) {
                        return -1;
                    }
                    const row = card.model.row(index);
                    let best = -1;
                    let distance = card.line ? Infinity : Kirigami.Units.gridUnit;
                    card.lineIndices.forEach(i => {
                        const d = Math.abs(mouseY - height * (1 - row[card.series[i].role] / card.yMax));
                        if (d < distance) {
                            distance = d;
                            best = i;
                        }
                    });
                    if (best >= 0 || barIndex < 0) {
                        return best;
                    }
                    return card.barIndices[barIndex % card.barIndices.length];
                }
                readonly property bool onLine: seriesIndex >= 0 && card.lineIndices.includes(seriesIndex)

                onClicked: if (seriesIndex >= 0) card.barClicked(index, seriesIndex)

                Rectangle {
                    readonly property bool thin: card.line || hoverArea.onLine
                    visible: hoverArea.index >= 0
                    x: thin ? card.pointX(hoverArea.index, hoverArea.width)
                     : hoverArea.barIndex >= 0 ? hoverArea.barIndex * hoverArea.width / hoverArea.barCount : hoverArea.index * hoverArea.width / card.count
                    width: thin ? 1 : hoverArea.barIndex >= 0 ? hoverArea.width / hoverArea.barCount : hoverArea.width / card.count
                    height: hoverArea.height
                    color: Kirigami.Theme.highlightColor
                    opacity: thin ? 0.8 : 0.2
                }

                Rectangle {
                    readonly property real value: hoverArea.onLine ? card.model.row(hoverArea.index)[card.series[hoverArea.seriesIndex].role] : 0
                    visible: hoverArea.onLine
                    width: Kirigami.Units.smallSpacing * 3
                    height: width
                    radius: width / 2
                    color: visible ? card.series[hoverArea.seriesIndex].color : "transparent"
                    border.color: Kirigami.Theme.backgroundColor
                    border.width: 2
                    x: card.pointX(hoverArea.index, hoverArea.width) - width / 2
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
    readonly property var lineIndices: series.map((s, i) => i).filter(i => line || !!series[i].line)
    readonly property var barIndices: series.map((s, i) => i).filter(i => !(line || !!series[i].line))
    readonly property bool mixed: lineIndices.length > 0 && barIndices.length > 0
    readonly property real slot: count > 0 ? chartLoader.width / count : 0

    // x of period `index` on a line: spread over the full width for line charts, over the bar group centres when mixed
    function pointX(index, width) {
        return line ? index * width / Math.max(count - 1, 1) : (index + 0.5) * width / count;
    }

    Component {
        id: barChart
        Charts.BarChart {
            yRange.from: 0
            yRange.to: card.yMax
            yRange.automatic: false
            spacing: 1
            valueSources: card.barIndices.map(i => card.valueSources[i])
            nameSource: Charts.ArraySource { array: card.barIndices.map(i => card.series[i].name) }
            colorSource: Charts.ArraySource { array: card.barIndices.map(i => card.series[i].color) }
        }
    }

    Component {
        id: lineChart
        Charts.LineChart {
            yRange.from: 0
            yRange.to: card.yMax
            yRange.automatic: false
            lineWidth: 2
            fillOpacity: card.mixed ? 0 : 0.1
            valueSources: card.lineIndices.map(i => card.valueSources[i])
            nameSource: Charts.ArraySource { array: card.lineIndices.map(i => card.series[i].name) }
            colorSource: Charts.ArraySource { array: card.lineIndices.map(i => card.series[i].color) }
        }
    }
}
