# Фонарик с регулировкой яркости (X01A)

`white:flash` принимает яркость 0–255, поэтому регулировка делается через sysfs.

## Файлы
| Откуда | Куда на телефоне |
|---|---|
| `x01a-torch` | `/usr/local/bin/x01a-torch` (755) |
| `x01a-torch-settings` | `/usr/local/bin/x01a-torch-settings` (755) |
| `main.qml` | `/usr/local/share/plasma/quicksettings/org.kde.plasma.quicksetting.flashlight/contents/ui/main.qml` |
| копия штатного `metadata.json` | рядом, в корне того же пакета |
| `org.nura.X01aTorch.desktop` | `/usr/local/share/applications/` |

`/usr/local/share` в `XDG_DATA_DIRS` стоит раньше `/usr/share`, поэтому оверрайд плитки
подхватывается без правки системных файлов.

## Поведение
- Короткое нажатие на плитку «Фонарик» — включить/выключить на запомненной яркости.
- Долгое нажатие — окно с ползунком яркости (GTK4/libadwaita).
- Уровень хранится в `~/.config/x01a-torch`.
- CLI: `x01a-torch on|off|toggle|state|set <1..255>`.

## Откат
```sh
sudo rm -rf /usr/local/share/plasma/quicksettings/org.kde.plasma.quicksetting.flashlight \
            /usr/local/bin/x01a-torch /usr/local/bin/x01a-torch-settings \
            /usr/local/share/applications/org.nura.X01aTorch.desktop
systemctl --user restart plasma-plasmashell
```
