# Состояние R22

R22 — **рабочий commit snapshot** для BALMUDA X01A / A101BM с Linux 7.3-rc7 + Nura/Plasma Mobile.

## Работает

- Самостоятельная загрузка с `boot_a`; `_b` не изменён.
- Экран, касания, вращение, Wi-Fi, Bluetooth, NFC, USB, датчики, Venus, Plasma Mobile.
- OV8856 и OV48B через `libcamera` CLI; полный кадр 4000×3000@30 для основной камеры.
- Фонарик `white:flash` с яркостью 0–255 и RGB `rgb:status`.

## Не является частью R22

- **Звук в R22 отсутствует**: `/proc/asound/cards` пуст. После R22 были экспериментальные r23–r28; они не входят в snapshot и не прошивались в `boot_a`.
- TFA98xx/TFA9888 динамик требует отдельной работы.
- GUI камер и доступ камеры из браузера описаны как незакрытые, хотя libcamera/PipeWire под ними работают.
- Косметика Plasma и Plymouth отложены.

## Firmware

Бинарные прошивки не публикуются. См. `docs/FIRMWARE.md`, `device/APKBUILD.firmware`, `tools/fetch-firmware.sh`.
