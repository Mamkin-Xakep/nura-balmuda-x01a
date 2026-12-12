# Сборка

Задача: из исходников получить загрузочный Linux (Nura / postmarketOS, Plasma
Mobile) для BALMUDA X01A / A101BM и прошить его в слот `_a`.

## 1. Что должно быть установлено

- `pmbootstrap` 3.x (Python, `./pmbootstrap.py` или `pmbootstrap` в `PATH`);
- checkout pmaports (`pmbootstrap init` создаст его в `~/.local/var/pmbootstrap/cache_git/pmaports`);
- кросс-компилятор aarch64 и `device-tree-compiler` — для ядра (см. README
  репозитория `linux-balmuda-x01a`);
- ~40 ГБ места: сборка пакетов и rootfs в chroot;
- прошивки Qualcomm/BALMUDA с вашего устройства — см. `FIRMWARE.md`.

## 2. Пакеты устройства

```sh
./scripts/install-into-pmaports.sh ~/pmaports
```

Кладёт `device-balmuda-x01a`, `linux-balmuda-x01a`, `firmware-balmuda-x01a` в
`device/testing/` и правки `libcamera`, `plasma-mobile` в `temp/`.

## 3. Ядро

```sh
git clone https://github.com/Mamkin-Xakep/linux-balmuda-x01a
cd linux-balmuda-x01a && ./build.sh
cp out/x01a-kernel.tar config-balmuda-x01a.aarch64 ~/pmaports/device/testing/linux-balmuda-x01a/
```

`x01a-kernel.tar` — это `/boot/vmlinuz`, `/boot/dtbs/qcom/sm7250-kc-mizuki04.dtb`,
модули и `kernel.release`. Пакет `linux-balmuda-x01a` просто распаковывает его в
корень, поэтому пересобранное ядро подхватывается без правки рецепта — нужно
только обновить `pkgrel` и суммы.

## 4. Сборка

Перед установкой проверьте, что UI совпадает с тем, что должно стоять на
телефоне. При `ui = console` получится консольная система без Plasma Mobile:

```sh
pmbootstrap config ui plasma-mobile
```

Дальше:

```sh
pmbootstrap checksum linux-balmuda-x01a firmware-balmuda-x01a device-balmuda-x01a
pmbootstrap build --arch aarch64 linux-balmuda-x01a
pmbootstrap build --arch aarch64 firmware-balmuda-x01a
pmbootstrap build --arch aarch64 device-balmuda-x01a
pmbootstrap install
```

`pmbootstrap install` собирает rootfs и `boot.img` (через `mkbootimg`, параметры —
в `deviceinfo`). Пароль пользователя задаётся при установке, SSH-ключи — по
`pmbootstrap init`.

## 5. Что получается

- rootfs (ext4) — корень системы, ставится в раздел `nura`;
- `boot.img` — ядро + initramfs + DTB для слота `boot_a`;
- `_b` (Android) не трогается.

Порядок прошивки и проверки — в `RESTORE.md`.

## 6. Частые грабли

- **`x01a-kernel.tar` не найден.** Его не публикуют: соберите сами (шаг 3) и
  запустите `pmbootstrap checksum linux-balmuda-x01a`, иначе `pkgrel` не совпадёт
  с суммой.
- **Телефон уходит в fastboot после загрузки.** Значит, ядро загрузилось, но
  initramfs/rootfs не смонтировался. Проверяйте на живом устройстве командой
  `fastboot boot boot.img` (одноразово), а не записью в `boot_a`.
- **Нет Wi-Fi/модема/камер.** Не установлен пакет прошивок или в нём не тот
  набор файлов: `firmware-balmuda-x01a` разбит на подпакеты (adreno, adsp,
  bluetooth, cdsp, ipa, modem, venus, wlan).
- **Сборка libcamera падает на патче.** Убедитесь, что версия пакета совпадает с
  pmaports, с которого снят патч (`_pkgver=0.8.0`); иначе обновите `0003-...patch`.
