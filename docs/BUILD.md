# Сборка

## Где что собирается

- Хост сборки: отдельная машина с `pmbootstrap`, конфиг ядра, дерево Linux 7.3-rc7. Адрес задаётся переменной `BUILD_HOST` (по умолчанию `root@buildhost.local`).
- Телефон: Nura в слоте `_a`; отладка по SSH через USB и `fastboot`.
- Готовые `boot.img`, `.apk`, резервные копии и прошивки **в репозиторий не кладутся**.

## Ядро

1. Положите дерево Linux 7.3-rc7 в `/root/ksu-balmuda/linux-v7.3` на хосте сборки.
2. Скопируйте `kernel/build-direct-linux.sh`, `kernel/*.dtsi`, `kernel/*.c`, `kernel/*.h`, `kernel/config-balmuda-x01a.aarch64` и `kernel/APKBUILD.linux` в соответствующие места хоста (скрипт сам кладёт файлы в дерево ядра и задаёт опции через `scripts/config`).
3. `X01A_ENTRY=none ./build-direct-linux.sh`.
4. Скопируйте `x01a-kernel.tar` и конфиг в каталог пакета `linux-balmuda-x01a`, поднимите `pkgrel`, затем:
   `su - pmos -c "cd pmbootstrap && export PMB_BIND_DEVNODES=1 && ./pmbootstrap.py checksum linux-balmuda-x01a && ./pmbootstrap.py build --arch aarch64 linux-balmuda-x01a"`.
5. Установите `.apk` на телефон (`apk add --no-network --allow-untrusted`), скопируйте `/boot/boot.img`.

## Проверка нового ядра

Только так:

```
fastboot set_active a
fastboot boot artifacts/nura/boot-rNN.img
```

После удачной загрузки — `fastboot flash boot_a boot-rNN.img`. **Никогда не прошивайте `_b`** (там Android); возврат: `fastboot set_active b`.

## Пакеты устройство/прошивки

`device/APKBUILD` и `device/APKBUILD.firmware` — рецепты. Файлы `firmware-balmuda-x01a` (`.mbn`, `.bin`, tar с прошивками) не публикуются: извлеките их со своего устройства. В `device/` лежат только текстовые конфигурации и скрипты.

## Дополнения

- `extras/torch/README.md` — установка и откат фонарика.
- `extras/plasma-cutout/` — патчи Plasma Mobile; накладываются на локальную копию `plasma-mobile` через `pmbootstrap build`.
- `extras/audio/` — заметки по адресам, клокам и конфигурации звука.

## Разделение на отдельные репозитории

`kernel/`, `device/` и `extras/` не ссылаются друг на друга путями внутри репозитория. Можно сделать три репозитория: `nura-x01a-kernel`, `nura-x01a-device`, `nura-x01a-extras` и обновить ссылки в README.
