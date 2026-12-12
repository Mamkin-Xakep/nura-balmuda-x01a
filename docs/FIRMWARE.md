# Прошивки: что нужно и откуда взять

Репозиторий содержит только рецепт. Бинарные файлы Qualcomm и BALMUDA
публиковать нельзя: они проприетарные, а калибровки Wi-Fi/BT/модема привязаны к
конкретному экземпляру телефона (MAC-адреса, калибровочные данные).

Пакет `firmware-balmuda-x01a` разбит на подпакеты: `adreno`, `adsp`, `bluetooth`,
`cdsp`, `ipa`, `modem`, `venus`, `wlan`. Без них работает только базовый вывод
изображения и USB; не будет Wi-Fi, модема, GPU-ускорения, камер, Venus.

## Источник 1: работающий телефон

Самый простой путь — если на телефоне уже стоит этот порт, все файлы уже лежат
в `/usr/lib/firmware`:

```sh
ssh user@<телефон> 'mkdir -p /tmp/fw/bt /tmp/fw/modem_pr && \
  cp -r /usr/lib/firmware/qcom/sm7250/balmuda/x01a/. /tmp/fw/ && \
  cp /usr/lib/firmware/qca/crbtfw32.tlv /usr/lib/firmware/qca/crnv32.bin \
     /usr/lib/firmware/qca/crnv32u.bin /tmp/fw/bt/ && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/balmuda/x01a/board.bin /tmp/fw/ && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/regdb.bin /tmp/fw/'
scp -r user@<телефон>:/tmp/fw ./x01a-firmware
tar czf x01a-firmware.tar.gz -C x01a-firmware .
```

`Shub.bin` и `FFE.bin` (сенсорный хаб QuickLogic EOS S3) лежат там же:
`/usr/lib/firmware/qcom/sm7250/balmuda/x01a/`.

**Важно:** APKBUILD ожидает `.mdt` и вызывает `pil-squasher`. С телефона
приходят уже собранные `.mbn` — тогда уберите из APKBUILD секцию `build()` и
поправьте `package()` под `.mbn`.

## Источник 2: стоковый OTA

Канонический источник для первичной сборки — архив обновления Android для
A101BM. В нём есть `firmware_mnt/image/*.mdt` и вендорные файлы:

```sh
unzip OTA.zip -d ota
find ota -type f \( -name '*.mdt' -o -name '*.mbn' -o -name '*.jsn' \) | head -30
```

Дальше сложите файлы в структуру, которую ждёт APKBUILD: `a620_zap.mdt`,
`adsp.mdt`, `adsp2.mdt`, `cdsp.mdt`, `modem.mdt`, `ipa_fws.mdt`, `venus.mdt`,
`wlanmdsp.mdt`, `bdwlan.bin`, `regdb.bin`, `modem_pr/`, `bt/`, и упакуйте в
`x01a-firmware.tar.gz`.

## Источник 3: Android на самом телефоне

Если есть root на стоковой прошивке:

```sh
adb shell 'cp -r /vendor/firmware_mnt/image /sdcard/fw-mdt; cp -r /vendor/firmware /sdcard/fw-vendor'
adb pull /sdcard/fw-mdt
adb pull /sdcard/fw-vendor
```

## Чего делать не нужно

Не публикуйте полученный `x01a-firmware.tar.gz` и не выкладывайте отдельные
калибровочные файлы (`bdwlan.bin`, `crnv32*`, `regdb.bin`, `modem_pr/*`): в них
данные вашего экземпляра. Делитесь только рецептом.
