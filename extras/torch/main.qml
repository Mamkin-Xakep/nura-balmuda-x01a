// SPDX-FileCopyrightText: 2022 Devin Lin <devin@kde.org>
// SPDX-License-Identifier: LGPL-2.0-or-later
// X01A: tap toggles the torch at the remembered level, long press opens
// the brightness slider (x01a-torch-settings).

import QtQuick 2.15

import org.kde.plasma.plasma5support as P5Support
import org.kde.plasma.private.mobileshell.quicksettingsplugin as QS

QS.QuickSetting {
    id: root

    property bool torchOn: false
    property int percent: 100

    text: i18n("Flashlight")
    status: torchOn ? percent + "%" : ""
    icon: torchOn ? "flashlight-on" : "flashlight-off"
    enabled: torchOn
    available: true
    settingsCommand: "x01a-torch-settings"

    function toggle() {
        torchOn = !torchOn;
        exec.run("x01a-torch " + (torchOn ? "on" : "off"));
    }

    P5Support.DataSource {
        id: exec
        engine: "executable"
        connectedSources: []

        function run(cmd) {
            connectSource(cmd);
        }

        onNewData: (source, data) => {
            if (source === "x01a-torch state") {
                const v = String(data.stdout).trim().split(" ");
                if (v.length === 3) {
                    root.torchOn = parseInt(v[0]) > 0;
                    root.percent = Math.round(parseInt(v[1]) * 100 / parseInt(v[2]));
                }
            }
            disconnectSource(source);
        }
    }

    Timer {
        interval: 2000
        running: true
        repeat: true
        triggeredOnStart: true
        onTriggered: exec.run("x01a-torch state")
    }
}
