# nura-x01a-pmaports — пакеты pmaports для BALMUDA X01A / A101BM

Пакеты [pmbootstrap](https://postmarketos.org) для телефона BALMUDA Phone
(X01A / A101BM, Qualcomm SM7250): конфигурация устройства, рецепт ядра, рецепт
прошивок и две правки к пакетам pmaports (libcamera и plasma-mobile).

Здесь **только рецепты и текстовые файлы**. Прошивок Qualcomm/BALMUDA, ядра,
образов и данных устройства нет: калибровки Wi-Fi/BT/модема привязаны к
конкретному экземпляру и не могут быть опубликованы.

Неофициальный проект, не связан с BALMUDA, Qualcomm, Nura или postmarketOS.

## Что внутри

| Путь | Содержимое |
|---|---|
| `device/testing/device-balmuda-x01a/` | `deviceinfo`, systemd-пресеты, правила udev, скрипты `esim`/`qmi-qrtr`, тема Plymouth, QML-тест железа |
| `device/testing/linux-balmuda-x01a/` | рецепт пакета ядра и `.config` (сам `x01a-kernel.tar` собирается из `linux-balmuda-x01a`) |
| `device/testing/firmware-balmuda-x01a/` | рецепт пакета прошивок (файлы извлекаются с устройства) |
| `temp/libcamera/` | патч `0003` — поддержка OV8856 и OV48B |
| `temp/plasma-mobile/` | правило udev для фонарика и патч Folio |
| `docs/` | сборка, прошивки, возврат в Android |
| `scripts/install-into-pmaports.sh` | раскладывает пакеты в готовый checkout pmaports |

## Быстрый старт

Нужен pmbootstrap 3.x и checkout pmaports.

```sh
git clone https://github.com/Mamkin-Xakep/nura-x01a-pmaports
cd nura-x01a-pmaports
./scripts/install-into-pmaports.sh ~/pmaports
```

Дальше:

1. Соберите ядро из [linux-balmuda-x01a](https://github.com/Mamkin-Xakep/linux-balmuda-x01a)
   и положите результат в пакет:

   ```sh
   cp ../linux-balmuda-x01a/out/x01a-kernel.tar \
      ~/pmaports/device/testing/linux-balmuda-x01a/
   cp ../linux-balmuda-x01a/config-balmuda-x01a.aarch64 \
      ~/pmaports/device/testing/linux-balmuda-x01a/
   ```

2. Подготовьте прошивки (без них не будет Wi-Fi, модема, GPU, камер и сенсорного
   хаба) — см. `docs/FIRMWARE.md`.

3. Пересчитайте контрольные суммы, соберите пакеты и образ:

   ```sh
   pmbootstrap checksum linux-balmuda-x01a firmware-balmuda-x01a
   pmbootstrap build --arch aarch64 linux-balmuda-x01a firmware-balmuda-x01a device-balmuda-x01a
   pmbootstrap install
   ```

   `pmbootstrap install` соберёт rootfs и `boot.img` по `deviceinfo`
   (`deviceinfo_generate_bootimg="true"`).

4. Прошивка: rootfs — в раздел Nura, ядро — в `boot_a`. Слот `_b` с Android не
   трогать. Подробности и возврат назад — `docs/RESTORE.md`.

## Что должно быть в deviceinfo

Ключевые поля (полностью — в `deviceinfo`):

```
deviceinfo_flash_method="fastboot"
deviceinfo_header_version="2"
deviceinfo_dtb="qcom/sm7250-kc-mizuki04"
deviceinfo_flash_offset_kernel="0x00008000"
deviceinfo_flash_offset_ramdisk="0x01000000"
deviceinfo_flash_offset_tags="0x00000100"
deviceinfo_flash_offset_dtb="0x01f00000"
deviceinfo_flash_pagesize="4096"
```

## Лицензии

- Рецепты и конфигурация в этом репозитории — **MIT** (файл `LICENSE`).
- Патчи к `libcamera` — **LGPL-2.1-or-later**, как сам libcamera.
- Правки к `plasma-mobile` — **GPL-2.0-or-later**, как plasma-mobile.
- Пакет ядра распространяет ядро под **GPL-2.0-only**; исходники — в
  `linux-balmuda-x01a`.

Авторство: см. `AI-AUTHORSHIP.md`.
