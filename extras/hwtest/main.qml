// BALMUDA Phone (X01A) hardware test. Reads sysfs and procfs through
// XMLHttpRequest, so it has to run with QML_XHR_ALLOW_FILE_READ=1.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import org.kde.plasma.quicksetting.flashlight

ApplicationWindow {
    id: win
    visible: true
    width: 540
    height: 1080
    title: "X01A Test"
    color: "#101418"

    property string accelDev: ""
    property string lightDev: ""
    property string bat: "/sys/class/power_supply/qcom-qg"
    property string usb: "/sys/class/power_supply/pm7250b-usb"
    property string flash: "/sys/class/leds/white:flash"
    property int nearLevel: 300

    property var acc: [0, 0, 0]
    property var gyr: [0, 0, 0]
    property int prox: 0
    property int als: 0
    property string lastKey: "—"

    function readFile(path) {
        var x = new XMLHttpRequest();
        try {
            x.open("GET", "file://" + path, false);
            x.send();
            return x.responseText.trim();
        } catch (e) {
            return "";
        }
    }
    // KWin takes the volume keys for its own shortcuts, so watch the
    // interrupt counters of the two key lines instead of key events.
    property var irqCount: ({})
    property var keyDown: ({})
    function pollKeys() {
        var lines = readFile("/proc/interrupts").split("\n");
        var map = { "pm8941_resin": "Громкость +", "Volume Down": "Громкость −", "pm8941_pwrkey": "Питание" };
        var down = {};
        for (var i = 0; i < lines.length; i++) {
            for (var irq in map) {
                if (!lines[i].endsWith(" " + irq))
                    continue;
                var f = lines[i].trim().split(/\s+/);
                var total = 0;
                for (var j = 1; j < f.length && /^\d+$/.test(f[j]); j++)
                    total += parseInt(f[j]);
                var prev = irqCount[irq];
                if (prev !== undefined && total !== prev) {
                    lastKey = map[irq] + "  (" + Qt.formatTime(new Date(), "hh:mm:ss") + ")";
                    down[irq] = true;
                }
                irqCount[irq] = total;
            }
        }
        keyDown = down;
    }
    function num(path) {
        var v = parseFloat(readFile(path));
        return isNaN(v) ? 0 : v;
    }
    function findIio() {
        for (var i = 0; i < 16; i++) {
            var d = "/sys/bus/iio/devices/iio:device" + i;
            var n = readFile(d + "/name");
            if (n === "eoss3-shub")
                accelDev = d;
            else if (n === "stk3310")
                lightDev = d;
        }
    }
    function poll() {
        if (accelDev !== "") {
            var s = num(accelDev + "/in_accel_scale");
            // Same 180 degree correction as the udev ACCEL_MOUNT_MATRIX
            acc = [-num(accelDev + "/in_accel_x_raw") * s,
                   -num(accelDev + "/in_accel_y_raw") * s,
                    num(accelDev + "/in_accel_z_raw") * s];
            var g = num(accelDev + "/in_anglvel_scale");
            gyr = [-num(accelDev + "/in_anglvel_x_raw") * g,
                   -num(accelDev + "/in_anglvel_y_raw") * g,
                    num(accelDev + "/in_anglvel_z_raw") * g];
        }
        if (lightDev !== "") {
            prox = num(lightDev + "/in_proximity_raw");
            als = num(lightDev + "/in_illuminance_raw");
        }
    }

    Component.onCompleted: findIio()

    Timer {
        interval: 100
        running: tabs.currentIndex === 1 || tabs.currentIndex === 2
        repeat: true
        onTriggered: { poll(); if (tabs.currentIndex === 2) pollKeys(); }
    }

    header: TabBar {
        id: tabs
        TabButton { text: "Тач" }
        TabButton { text: "Движение" }
        TabButton { text: "Датчики" }
        TabButton { text: "Питание" }
    }

    Item {
        anchors.fill: parent
        focus: true
        Keys.onPressed: (ev) => {
            var names = {};
            names[Qt.Key_VolumeUp] = "Громкость +";
            names[Qt.Key_VolumeDown] = "Громкость −";
            names[Qt.Key_PowerOff] = "Питание";
            names[Qt.Key_Camera] = "Камера";
            lastKey = (names[ev.key] || ("код " + ev.key)) + "  (" + Qt.formatTime(new Date(), "hh:mm:ss") + ")";
        }

        StackLayout {
            anchors.fill: parent
            currentIndex: tabs.currentIndex

            // --- Touch ---
            Item {
                id: touchPage
                property var colors: ["#ff5252", "#40c4ff", "#69f0ae", "#ffd740", "#e040fb",
                                      "#ff6e40", "#18ffff", "#b2ff59", "#ffab40", "#ffffff"]
                property var strokes: []

                Canvas {
                    id: canvas
                    anchors.fill: parent
                    onPaint: {
                        var ctx = getContext("2d");
                        ctx.reset();
                        ctx.lineWidth = 6;
                        ctx.lineCap = "round";
                        for (var i = 0; i < touchPage.strokes.length; i++) {
                            var s = touchPage.strokes[i];
                            if (s.pts.length < 2)
                                continue;
                            ctx.strokeStyle = s.color;
                            ctx.beginPath();
                            ctx.moveTo(s.pts[0].x, s.pts[0].y);
                            for (var j = 1; j < s.pts.length; j++)
                                ctx.lineTo(s.pts[j].x, s.pts[j].y);
                            ctx.stroke();
                        }
                    }
                }

                MultiPointTouchArea {
                    id: mpta
                    anchors.fill: parent
                    maximumTouchPoints: 10
                    property var active: ({})
                    property int count: 0
                    onPressed: (pts) => {
                        for (var i = 0; i < pts.length; i++) {
                            var p = pts[i];
                            var s = { color: touchPage.colors[p.pointId % 10], pts: [Qt.point(p.x, p.y)] };
                            touchPage.strokes.push(s);
                            active[p.pointId] = s;
                        }
                        count = touchPoints.filter(t => t.pressed).length;
                    }
                    onUpdated: (pts) => {
                        for (var i = 0; i < pts.length; i++) {
                            var s = active[pts[i].pointId];
                            if (s)
                                s.pts.push(Qt.point(pts[i].x, pts[i].y));
                        }
                        canvas.requestPaint();
                    }
                    onReleased: (pts) => {
                        for (var i = 0; i < pts.length; i++)
                            delete active[pts[i].pointId];
                        count = touchPoints.filter(t => t.pressed).length;
                    }
                    touchPoints: [
                        TouchPoint {}, TouchPoint {}, TouchPoint {}, TouchPoint {}, TouchPoint {},
                        TouchPoint {}, TouchPoint {}, TouchPoint {}, TouchPoint {}, TouchPoint {}
                    ]
                }

                Repeater {
                    model: mpta.touchPoints
                    Rectangle {
                        visible: modelData.pressed
                        width: 90; height: 90; radius: 45
                        x: modelData.x - 45; y: modelData.y - 45
                        color: "transparent"
                        border.width: 3
                        border.color: touchPage.colors[index]
                        Text {
                            anchors.centerIn: parent
                            text: index + 1
                            color: "white"
                            font.pixelSize: 26
                        }
                    }
                }

                Label {
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.margins: 12
                    color: "#cfd8dc"
                    font.pixelSize: 20
                    text: "Касаний сейчас: " + mpta.count + "\nРисуйте пальцами, до 10 сразу"
                }
                Button {
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: 20
                    text: "Очистить"
                    onClicked: { touchPage.strokes = []; canvas.requestPaint(); }
                }
            }

            // --- Motion ---
            ColumnLayout {
                spacing: 16
                Item { Layout.preferredHeight: 8 }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "#cfd8dc"
                    font.pixelSize: 22
                    text: win.accelDev === "" ? "Хаб датчиков не найден" : "Уровень (шарик скатывается вниз)"
                }

                Rectangle {
                    id: level
                    Layout.alignment: Qt.AlignHCenter
                    width: Math.min(win.width - 60, 420)
                    height: width
                    radius: width / 2
                    color: "#1c252c"
                    border.color: "#455a64"
                    border.width: 2
                    Rectangle {
                        anchors.centerIn: parent
                        width: 40; height: 40; radius: 20
                        color: "transparent"; border.color: "#607d8b"
                    }
                    Rectangle {
                        width: 56; height: 56; radius: 28
                        color: Math.abs(win.acc[0]) < 0.5 && Math.abs(win.acc[1]) < 0.5 ? "#69f0ae" : "#40c4ff"
                        x: level.width / 2 - 28 - Math.max(-1, Math.min(1, win.acc[0] / 9.81)) * (level.width / 2 - 28)
                        y: level.height / 2 - 28 + Math.max(-1, Math.min(1, win.acc[1] / 9.81)) * (level.height / 2 - 28)
                        Behavior on x { NumberAnimation { duration: 90 } }
                        Behavior on y { NumberAnimation { duration: 90 } }
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "white"
                    font.family: "monospace"
                    font.pixelSize: 21
                    text: "Акселерометр, м/с²\n" +
                          "X " + win.acc[0].toFixed(2).padStart(7) +
                          "  Y " + win.acc[1].toFixed(2).padStart(7) +
                          "  Z " + win.acc[2].toFixed(2).padStart(7) + "\n" +
                          "|g| = " + Math.sqrt(win.acc[0] * win.acc[0] + win.acc[1] * win.acc[1] + win.acc[2] * win.acc[2]).toFixed(2) +
                          "\n\nГироскоп, °/с\n" +
                          "X " + (win.gyr[0] * 57.2958).toFixed(1).padStart(7) +
                          "  Y " + (win.gyr[1] * 57.2958).toFixed(1).padStart(7) +
                          "  Z " + (win.gyr[2] * 57.2958).toFixed(1).padStart(7)
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "#cfd8dc"
                    font.pixelSize: 20
                    text: {
                        var x = win.acc[0], y = win.acc[1], z = win.acc[2];
                        if (Math.abs(z) > 7.5) return z > 0 ? "Лежит экраном вверх" : "Лежит экраном вниз";
                        if (Math.abs(y) >= Math.abs(x)) return y > 0 ? "Стоит вертикально" : "Вверх ногами";
                        return x > 0 ? "Повёрнут на левый бок" : "Повёрнут на правый бок";
                    }
                }
                Item { Layout.fillHeight: true }
            }

            // --- Proximity / light / keys ---
            ColumnLayout {
                spacing: 18
                Item { Layout.preferredHeight: 8 }

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    width: Math.min(win.width - 60, 420)
                    height: 170
                    radius: 16
                    color: win.prox >= win.nearLevel ? "#c62828" : "#2e7d32"
                    Label {
                        anchors.centerIn: parent
                        horizontalAlignment: Text.AlignHCenter
                        color: "white"
                        font.pixelSize: 26
                        text: (win.prox >= win.nearLevel ? "БЛИЗКО" : "Далеко") +
                              "\nприближение: " + win.prox + " (порог " + win.nearLevel + ")"
                    }
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "#cfd8dc"
                    font.pixelSize: 18
                    text: "Поднесите ладонь к верхней части экрана"
                }

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    width: Math.min(win.width - 60, 420)
                    height: 120
                    radius: 16
                    color: Qt.rgba(1, 0.85, 0.3, Math.min(1, 0.1 + Math.log(1 + win.als) / 8))
                    Label {
                        anchors.centerIn: parent
                        color: "black"
                        font.pixelSize: 24
                        text: "Освещённость (сырое): " + win.als
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "white"
                    font.pixelSize: 22
                    horizontalAlignment: Text.AlignHCenter
                    text: "Кнопки громкости и питания\nпоследняя: " + win.lastKey
                }
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 16
                    Repeater {
                        model: [["pm8941_resin", "Громк. +"], ["Volume Down", "Громк. −"], ["pm8941_pwrkey", "Питание"]]
                        Rectangle {
                            width: 130; height: 70; radius: 12
                            color: win.keyDown[modelData[0]] ? "#ffd740" : "#263238"
                            Label {
                                anchors.centerIn: parent
                                text: modelData[1]
                                color: win.keyDown[modelData[0]] ? "black" : "white"
                                font.pixelSize: 20
                            }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
            }

            // --- Power / flash ---
            ColumnLayout {
                id: powerPage
                spacing: 14
                property string info: ""
                function refresh() {
                    var cur = num(bat + "/current_now") / 1000;
                    info = "Заряд: " + readFile(bat + "/capacity") + " %\n" +
                           "Состояние: " + readFile(bat + "/status") + "\n" +
                           "Напряжение: " + (num(bat + "/voltage_now") / 1e6).toFixed(3) + " В\n" +
                           "Ток: " + cur.toFixed(0) + " мА\n" +
                           "USB подключён: " + (readFile(usb + "/online") === "1" ? "да" : "нет") + "\n" +
                           "Тип USB: " + readFile(usb + "/usb_type");
                }
                Timer {
                    interval: 1000
                    running: tabs.currentIndex === 3
                    repeat: true
                    triggeredOnStart: true
                    onTriggered: powerPage.refresh()
                }
                Item { Layout.preferredHeight: 8 }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "white"
                    font.pixelSize: 24
                    text: powerPage.info
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    enabled: FlashlightUtil.available
                    text: FlashlightUtil.torchEnabled ? "Фонарик: выключить" : "Фонарик: включить"
                    onClicked: FlashlightUtil.toggleTorch()
                }
                Item { Layout.fillHeight: true }
            }
        }
    }

    onClosing: if (FlashlightUtil.torchEnabled) FlashlightUtil.toggleTorch()
}
