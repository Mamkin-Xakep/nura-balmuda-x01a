# Plasma Mobile: обход выреза камеры и скруглённых углов на BALMUDA Phone (X01A / A101BM)

Плата `mizuki04` (`kc,mizuki04`), SoC SM7250, экран 1080×1920, scale KWin = 3
(логический размер 360×640).

## Откуда взяты числа

LineageOS 24 device tree от glebn2:
`android_device_balmuda_A101BM`, ветка `lineage-24.0`.

`overlay/frameworks/base/core/res/res/values/config.xml`:

| параметр | значение | смысл |
|---|---|---|
| `config_mainBuiltInDisplayCutout` | `M 900,105 A 50,50 0 1,0 1000,105 A 50,50 0 1,0 900,105 Z @left` | круглое отверстие камеры: центр (950, 105), радиус 50 px → **правый верхний угол**, 130 px от правого края, 55…155 px по вертикали |
| `config_mainBuiltInDisplayCutoutRectApproximation` | `M 885,0 L 1080,0 L 1080,164 L 885,164 Z @left` | прямоугольник выреза: x 885…1080, y 0…164 |
| `rounded_corner_radius`, `_top`, `_bottom` | `75px` | радиус скруглённых углов, все четыре |
| `status_bar_height_default` / `_portrait` | `164px` | высота статус-бара (перекрывает вырез) |
| `quick_qs_offset_height` | `164px` | |
| `config_fillMainBuiltInDisplayCutout` | `false` | |

`overlay/frameworks/base/packages/SystemUI/res/values/dimens.xml`:
`rounded_corner_content_padding = 8dp`, `status_bar_padding_end = 0dp`,
`status_bar_icons_padding_end = 0dp`.

Плотность: `BoardConfig.mk: TARGET_SCREEN_DENSITY := 404`, `vendor.prop:
ro.sf.lcd_density=404` → 1 dp = 404/160 = 2.525 px, то есть 8 dp ≈ 20 px.
Все значения в overlay уже заданы в физических пикселях 1080×1920, пересчёт
нужен только для `dimens.xml`.

На телефоне разрешение подтверждено: `/sys/class/drm/card0-DSI-1/modes` =
`1080x1920`, `kscreen-doctor -o` → `Scale: 3`.

## Что меняется в Plasma Mobile

Используется штатный механизм device-preset'ов Plasma Mobile 6 (пакет
`plasma-mobile`, каталог `/usr/share/plasma-mobile-device-presets/`).
`plasma-mobile-envmanager` при старте сессии определяет устройство по
`/sys/firmware/devicetree/base/compatible` (здесь — `kc,mizuki04`), читает
`<id>.conf` и переносит значения в `~/.config/plasma-mobile/plasmamobilerc`,
откуда их по D-Bus (`org.kde.plasmashell /Mobile/Panels/DSI1`) забирает оболочка.
Значения в preset'е задаются в **физических** пикселях — оболочка делит их на
scale вывода. QML-файлы править не пришлось.

Файл: `kc,mizuki04.conf` → `/usr/share/plasma-mobile-device-presets/kc,mizuki04.conf`
(права 644, root).

Содержимое (кратко):

* `[Panels][Top]` — верхний физический край, где камера:
  `statusBarHeight=164` (как в LineageOS), `leftPadding=180`, `rightPadding=20`.
* `[Panels][Right]` — правый край (отверстие в 80…180 px от него):
  `leftPadding=20`, `rightPadding=150`.
* `[Panels][Bottom]`, `[Panels][Left]` — только скруглённые углы:
  отступы 40 и 30 px.

Группы в preset'е — это физические края корпуса в «естественной» ориентации;
Plasma сама выбирает нужную группу по текущему повороту экрана (для верхней
панели и для нижней — разные группы).

**Важная особенность (не опечатка):** в `StatusBar.qml` из plasma-mobile 6.8.3
(и в master) `leftPadding`/`rightPadding` перепутаны — значение `leftPadding`
из preset'а уходит в визуальный ПРАВЫЙ отступ статус-бара, а `rightPadding` — в
левый. Поэтому «большое» число, которое уводит иконки от камеры, лежит в
`leftPadding`. Та же логика в штатном `nothing,spacewar.conf`. Панель навигации
использует эти же значения без перестановки.

## Установка

```sh
install -m644 'kc,mizuki04.conf' '/usr/share/plasma-mobile-device-presets/kc,mizuki04.conf'
# применить без перелогина (из окружения сессии user):
plasma-mobile-envmanager --apply-settings
```

Перезапуск plasmashell не обязателен: `plasmashell` следит за
`plasmamobilerc` через `KConfigWatcher` и подхватывает значения на ходу.

В пакете `device-balmuda-x01a` достаточно положить файл в
`/usr/share/plasma-mobile-device-presets/` (и добавить `plasma-mobile` в
`depends` соответствующего subpackage'а `device-balmuda-x01a-plasma-mobile`,
если такой будет).

## Откат

Резервные копии на телефоне: `~/x01a-cutout-backup/`
(`plasmamobilerc`, `kwinrc`, `kdeglobals`, каталог `config-plasma-mobile`,
`plasmamobilerc.after`, `installed-preset-kc,mizuki04.conf`).

Скрипт `rollback.sh`: удаляет preset, удаляет
`~/.config/plasma-mobile/plasmamobilerc` и перезапускает plasmashell.
Вручную:

```sh
sudo rm -f '/usr/share/plasma-mobile-device-presets/kc,mizuki04.conf'
rm -f ~/.config/plasma-mobile/plasmamobilerc
systemctl --user restart plasma-plasmashell
```

Ничего, кроме этих двух файлов, не менялось: `kwinrc`, `kdeglobals`,
`~/.config/plasmamobilerc` остались как были.

## Скриншоты

`screenshots/portrait-homescreen.png` — портрет после правки: часы слева с
отступом, иконки и «100 %» заканчиваются до отверстия камеры.
`screenshots/portrait-edges.png` — верхняя/нижняя полосы с красной разметкой:
окружность — отверстие камеры по данным LineageOS, дуги в углах — радиус 75 px.
`screenshots/landscape-rotated-right-edges.png` — то же в ландшафте.

Скриншоты снимались через `org.kde.KWin.ScreenShot2` (`CaptureWorkspace`,
опция `native-resolution`) скриптом `kwinshot.py` (python3 + PyGObject, на
телефоне): `python3 kwinshot.py out.png --overlay` в окружении сессии user.
Сохраняются только верхние и нижние 260 строк, чтобы в кадр не попадало
содержимое приложений.

## Что не сделано

* Маскировка самих скруглённых углов (как `rounded_corner_radius` в SystemUI)
  в KWin/Plasma Mobile не реализована — штатной опции нет, только сторонний
  эффект KWin (ShapeCorners), он не установлен. Содержимое окон по-прежнему
  доходит до физических углов.
* «Безопасная зона» для самих приложений (аналог Android display cutout API)
  в Wayland/Plasma отсутствует; отступы касаются только панелей оболочки.
* `centerSpacing` из спецификации preset'ов в 6.8.3 оболочкой ещё не
  используется (нужен для вырезов по центру, здесь не требуется).
