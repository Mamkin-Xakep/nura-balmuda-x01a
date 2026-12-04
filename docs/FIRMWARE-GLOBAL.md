# Firmware for the global community

**Do not commit proprietary firmware to GitHub.** This R22 repository contains source code and recipes only. Every user should extract binaries from **their own** stock device/OTA, or obtain them from a licensed source.

## Required firmware

Package recipe: `device/APKBUILD.firmware`. Target root: `/usr/lib/firmware/`.

### 1. `x01a-firmware.tar.gz`

A tarball normally unpacking to `x01a-firmware/`, with:

- GPU/display: `a620_zap.mbn` or `a620_zap.mdt` + sections.
- ADSP/LPASS: `adsp.mbn`, `adsp2.mbn`, `adspr.jsn`, `adsps.jsn`, `adspua.jsn`.
- CDSP: `cdsp.mbn`, `cdsp*.jsn`.
- IPA: `ipa_fws.mbn`.
- Cellular modem: `modem.mbn`, `modem*.jsn`, `modem_pr/`. Do not publish modem calibration.
- Video: `venus.mbn`.
- Wi-Fi DSP: `wlanmdsp.mbn`.
- Wi-Fi board data: `bdwlan.bin`, `regdb.bin`.
- Bluetooth: `bt/crbtfw32.tlv`, `bt/crnv32.bin`, `bt/crnv32u.bin`.
- Sensor hub source args are separate files below.

If your source has split `name.mdt`, `name.b00`, `name.b01`, ... run `pil-squasher name.mdt name.mbn`. On an already-working X01A, `*.mbn` in `/usr/lib/firmware/qcom/sm7250/balmuda/x01a/` are already squashed; disable `build()` in `APKBUILD.firmware`.

### 2. `Shub.bin`, `FFE.bin`

QuickLogic EOS S3 sensor-hub firmware. Passed as separate sources to `firmware-balmuda-x01a`; installed to `/usr/lib/firmware/qcom/sm7250/balmuda/x01a/`.

### 3. Local installation paths

`_fwdir` = `/usr/lib/firmware/qcom/sm7250/balmuda/x01a`.

- `_fwdir/a620_zap.mbn`
- `_fwdir/adsp.mbn`, `_fwdir/adsp2.mbn`, `_fwdir/adsp*.jsn`
- `_fwdir/cdsp.mbn`, `_fwdir/cdsp*.jsn`
- `_fwdir/ipa_fws.mbn`
- `_fwdir/modem.mbn`, `_fwdir/modem*.jsn`, `_fwdir/modem_pr/`
- `_fwdir/venus.mbn`
- `_fwdir/wlanmdsp.mbn`
- `_fwdir/Shub.bin`, `_fwdir/FFE.bin`
- `/usr/lib/firmware/ath10k/WCN3990/hw1.0/balmuda/x01a/board.bin` (source `bdwlan.bin`)
- `/usr/lib/firmware/ath10k/WCN3990/hw1.0/regdb.bin`
- `/usr/lib/firmware/qca/crbtfw32.tlv`
- `/usr/lib/firmware/qca/crnv32.bin`, `/usr/lib/firmware/qca/crnv32u.bin`

## Extraction recipes

### From your own working Nura phone

Use `tools/fetch-firmware.sh`, or:

```
ssh <phone-ssh> 'mkdir -p /tmp/x01a-fw && \
  cp -r /usr/lib/firmware/qcom/sm7250/balmuda/x01a/. /tmp/x01a-fw/ && \
  cp /usr/lib/firmware/qca/crbtfw32.tlv /usr/lib/firmware/qca/crnv32.bin \
     /usr/lib/firmware/qca/crnv32u.bin /tmp/x01a-fw/bt/ && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/balmuda/x01a/board.bin /tmp/x01a-fw/bdwlan.bin && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/regdb.bin /tmp/x01a-fw/regdb.bin'
scp -r <phone-ssh>:/tmp/x01a-fw/. ./x01a-firmware/
tar czf x01a-firmware.tar.gz -C x01a-firmware .
```

`Shub.bin`/`FFE.bin` are in `_fwdir`; copy them separately if your tar layout expects separate APK source files. The shell script `tools/fetch-firmware.sh` builds a local archive.

### From your own stock OTA

```
unzip your-ota.zip -d ota
find ota -type f \( -name '*.mdt' -o -name '*.b[0-9][0-9]' -o -name '*.mbn' -o -name '*.jsn' \) | head
```

Take firmware from `firmware_mnt/image/`, vendor firmware directories, and board data. Repack with the layout above. Keep your OTA local.

### From Android stock with root

```
adb pull /vendor/firmware_mnt/image
adb pull /vendor/firmware
```

Then repack; do not push resulting archives back to Git.

## Never commit

No private or device-specific material: `modem_pr`, modem EFS, `modemst1/2`, `persist`, `efs`, `IMEI`, MAC addresses, Wi-Fi SSID/passwords, Bluetooth pairing data, phone number, operator name, serial numbers, keys. No proprietary `.mbn/.mdt/.bin/.tar` unless your license explicitly permits redistribution. Calibrated `bdwlan.bin`, `crnv32.bin`, `regdb.bin`, `Shub.bin`, `FFE.bin`, and `modem_pr` are **local-only**. Publish SHA512 and a pointer to your licensed source instead. `docs/PRIVACY.md` has a pre-commit checklist.
