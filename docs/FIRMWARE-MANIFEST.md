# Firmware manifest for R22

Everything below is proprietary and is **not committed**. Names match `device/APKBUILD.firmware`. Install paths are relative to `/usr/lib/firmware/`.

## Container passed to the package

- `x01a-firmware.tar.gz` — source tarball. Normally unpacks to `x01a-firmware/`. Contains `.mdt`, `.mbn`, `.jsn`, `bt/`, `modem_pr/`, board data.
- `Shub.bin`, `FFE.bin` — QuickLogic EOS S3 sensor hub firmware.

## GPU / display / DSP / cellular / WLAN

Source layout in the tarball and final target `_fwdir = qcom/sm7250/balmuda/x01a`:

| File(s) | Final path | Loaded for |
|---|---|---|
| `a620_zap.mbn` | `$_fwdir/a620_zap.mbn` | Adreno GPU zap firmware |
| `adsp.mbn`, `adsp2.mbn`, `adspr.jsn`, `adsps.jsn`, `adspua.jsn` | `$_fwdir/` | ADSP/LPASS audio+sensors DSP |
| `cdsp.mbn`, `cdspr.jsn`, `cdspua.jsn` | `$_fwdir/` | CDSP |
| `ipa_fws.mbn` | `$_fwdir/ipa_fws.mbn` | IPA |
| `modem.mbn`, `modemr.jsn`, `modemuw.jsn`, `modem_pr/` | `$_fwdir/` | modem; **do not publish** modem EFS/mcfg calibration |
| `venus.mbn` | `$_fwdir/venus.mbn` | Venus video codec |
| `wlanmdsp.mbn` | `$_fwdir/wlanmdsp.mbn` | WCN3990 WLAN DSP (loaded by modem) |
| `bdwlan.bin` | `ath10k/WCN3990/hw1.0/balmuda/x01a/board.bin` | Wi-Fi board data |
| `regdb.bin` | `ath10k/WCN3990/hw1.0/regdb.bin` | Wi-Fi regulatory db |
| `crbtfw32.tlv` | `qca/crbtfw32.tlv` | Bluetooth firmware |
| `crnv32.bin`, `crnv32u.bin` | `qca/crnv32.bin`, `qca/crnv32u.bin` | Bluetooth NVM/calibration — **do not publish** |
| `Shub.bin`, `FFE.bin` | `$_fwdir/Shub.bin`, `$_fwdir/FFE.bin` | QuickLogic EOS S3 sensor hub |

## `.mdt` vs `.mbn`

Stock OTA and `/vendor/firmware_mnt/image` usually provide split sections: `name.mdt`, `name.b00`, `name.b01`, ... The APKBUILD uses `pil-squasher name.mdt name.mbn`. On an already-running Nura phone, `$_fwdir/*.mbn` are already squashed; then skip `pil-squasher` and disable `build()` in `device/APKBUILD.firmware`.

## How to extract legally

1. **Best for your own machine:** use `tools/fetch-firmware.sh` against your working X01A. It copies files to `x01a-firmware/` and makes a local tarball. Run it on your own device; do not upload output.
2. **OTA:** unpack your own stock OTA ZIP; take `firmware_mnt/image/*.mdt*`, `firmware_mnt/image/*.mbn`, `firmware_mnt/image/*.jsn`, vendor firmware, `bdwlan.bin`, `regdb.bin`, BT `cr*`, `Shub.bin`, `FFE.bin`; pack as above.
3. **Android stock root:** `adb pull /vendor/firmware_mnt/image`, `adb pull /vendor/firmware`, pack as above.

## Never commit

`modem_pr`, EFS, `modemst`, `persist`, `modemst1/2`, `IMEI`, MAC addresses, `bdwlan.bin`, `crnv32.bin`, `regdb.bin`, `boot`, `recovery`, `persist`, device keys, Wi-Fi passwords, Bluetooth pairing data, phone number, operator identity. Publish hashes only if your firmware license allows it.
