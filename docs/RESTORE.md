# Прошивка и возврат

Разметка: слот `_a` — Linux (разделы `boot_a` и `nura`), слот `_b` — Android
(`boot_b`, `super`, `userdata`). Android в `_b` этот порт не изменяет.

## Проверить новое ядро, ничего не записывая

```sh
fastboot set_active a
fastboot boot boot.img
```

Одноразовая загрузка: если что-то не так, достаточно выключить и включить
телефон — в `boot_a` осталось прежнее ядро.

## Прошить

```sh
# rootfs (ext4) — в раздел nura
fastboot flash nura nura-root.img

# ядро и initramfs — в слот _a
fastboot flash boot_a boot.img

fastboot set_active a
fastboot reboot
```

`nura` — отдельный раздел (~54 ГБ). Если образ меньше раздела, при первой
загрузке файловая система расширяется сама (postmarketOS `resize_rootfs`).

## Чистая установка

`fastboot flash nura ...` перезаписывает раздел целиком, то есть удаляет всё
содержимое прежней установки: домашний каталог, настройки, сохранённые сети.
Именно это и есть чистая установка — отдельно форматировать раздел не нужно.

Разделы Android (`super`, `userdata`, `metadata`) при этом не затрагиваются.

## Вернуться в Android

```sh
fastboot set_active b
fastboot reboot
```

Обратно в Linux:

```sh
fastboot set_active a
fastboot reboot
```

## Если телефон не поднимается

1. Зажать кнопку питания на 10–15 секунд — аппарат выключится.
2. Войти в загрузчик (кнопка питания + громкость вниз) и вернуть рабочий слот:
   `fastboot set_active b` (Android) или прошить заведомо рабочее `boot.img` в
   `boot_a`.
3. Журнал предыдущей загрузки читается уже после возврата в систему:
   `journalctl --list-boots`, `journalctl -b -1 --no-pager | tail -100`.

## Чего не делать

- Не прошивать ничего в `_b`, `modem`, `modemst*`, `persist`, `fsg`, `frp`.
- Не включать мобильные данные при отладке — только Wi-Fi.
- Не менять профили eSIM без резервной копии.
