# Откуда взять бинарные файлы

Репозиторий содержит только рецепты. Прошивки Qualcomm и BALMUDA **нельзя** просто закоммитить в GitHub: они проприетарные, а часть файлов (калибровка Wi-Fi/BT/модема) привязана к конкретному экземпляру телефона.

## Что реально нужно для сборки

1. `x01a-firmware.tar.gz` — набор `.mdt`/`.mbn` для DSP/модема/GPU/Venus/WLAN + BT + board data.
2. `Shub.bin`, `FFE.bin` — прошивка сенсорного хаба QuickLogic EOS S3.
3. `x01a-kernel.tar` и `config-balmuda-x01a.aarch64` — **генерируются при сборке ядра**, скачивать не нужно.
4. `boot.img` и `.apk` — собираются локально, в репозиторий не попадают.

## Источник 1: уже работающий телефон (самый простой)

На телефоне с Nura все прошивки уже установлены пакетом `firmware-balmuda-x01a`:

```
ssh user@<phone> 'mkdir -p /tmp/fw/bt /tmp/fw/modem_pr && \
  cp -r /usr/lib/firmware/qcom/sm7250/balmuda/x01a/. /tmp/fw/ && \
  cp /usr/lib/firmware/qca/crbtfw32.tlv /usr/lib/firmware/qca/crnv32.bin \
     /usr/lib/firmware/qca/crnv32u.bin /tmp/fw/bt/ && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/balmuda/x01a/board.bin /tmp/fw/ && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/regdb.bin /tmp/fw/'
scp -r user@<phone>:/tmp/fw ./x01a-firmware
tar czf x01a-firmware.tar.gz -C x01a-firmware .
```

`Shub.bin`/`FFE.bin` лежат там же: `/usr/lib/firmware/qcom/sm7250/balmuda/x01a/{Shub.bin,FFE.bin}`.

**Важно:** APKBUILD в `device/APKBUILD.firmware` ожидает `.mdt` и прогоняет `pil-squasher`. С телефона вы получаете уже готовые `.mbn`. Если берёте файлы оттуда, уберите из APKBUILD секцию `build()` (вызов `pil-squasher`) и поправьте `package()` под `.mbn`.

## Источник 2: стоковый OTA

Стоковый архив (в нашей лаборатории он был `/root/ksu-balmuda/OTA.zip`) содержит раздел `firmware_mnt/image/*.mdt` и вендорные файлы. Это **канонический источник** для первичной сборки пакета с `pil-squasher`:

```
unzip OTA.zip -d ota
find ota -type f \( -name '*.mdt' -o -name '*.mbn' -o -name '*.jsn' \) | head -30
```

Дальше сложите файлы в структуру, которую ждёт APKBUILD (`a620_zap.mdt`, `adsp.mdt`, `adsp2.mdt`, `cdsp.mdt`, `modem.mdt`, `ipa_fws.mdt`, `venus.mdt`, `wlanmdsp.mdt`, `bdwlan.bin`, `regdb.bin`, `modem_pr/`, `bt/`) и упакуйте в `x01a-firmware.tar.gz`.

## Источник 3: Android-устройство

При наличии root на стоке:

```
adb shell 'cp -r /vendor/firmware_mnt/image /sdcard/fw-mdt; cp -r /vendor/firmware /sdcard/fw-vendor'
adb pull /sdcard/fw-mdt
adb pull /sdcard/fw-vendor
```

## Что НЕ публиковать

- `modem_pr/mcfg/configs/...` и EFS/калибровки — содержат данные, специфичные для устройства (включая IMEI-зависимые параметры).
- `bdwlan.bin` / `crnv32.bin` — калибровка Wi-Fi/Bluetooth конкретного экземпляра.
- любые файлы с MAC-адресами, серийными номерами, телефонными номерами.
- резервные копии разделов (`backup/`), `persist`, `modemst1/2`, `efs`.

Для воспроизводимости достаточно опубликовать **SHA512** бинарников (они уже есть в `device/APKBUILD.firmware`) и инструкцию, где их взять легально.

## Юридическое

Qualcomm/BALMUDA proprietary firmware распространяется по лицензиям вендора. Публикация на GitHub может нарушать эти лицензии. Безопасный вариант: репозиторий с рецептами + `fetch-firmware.sh`, который пользователь запускает у себя и сам добывает файлы из своей же прошивки. GitHub LFS проблему не решает — это всё та же публикация.
