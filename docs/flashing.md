# Прошивка плати FocusDesk

Версія ESP-IDF: **v5.3.6**. Плата: ESP32-S3 DevKit. Усі кроки виконуються в **IDF PowerShell**
(ярлик ESP-IDF), не в MSYS2 і не в cmd.

## Один раз на новому комп'ютері
1. Встановити ESP-IDF v5.3.6 через ESP-IDF Installation Manager (EIM).
2. `git clone https://github.com/yuriibranents/focusdesk.git`, потім `cd focusdesk`.
3. `idf.py set-target esp32s3`

## Кожного разу
```
cd <тека репозиторію>
git checkout main
git pull
[System.IO.Ports.SerialPort]::GetPortNames()      # номер порту, наприклад COM10
idf.py -p COM10 flash monitor
```
- `flash` збирає змінене і заливає завантажувач, таблицю розділів і застосунок.
- Вийти з монітора: **Ctrl+]**. Висмикувати кабель можна після появи логів `app:`.

## Чистий старт (стерти NVS і весь flash)
```
idf.py -p COM10 erase-flash
idf.py -p COM10 flash monitor
```

## Якщо не прошивається
| Симптом | Що робити |
|---|---|
| Порту нема в списку | інший кабель (потрібен data-кабель), інший USB-порт |
| `Failed to connect` | затисни BOOT, натисни й відпусти RESET, відпусти BOOT, повтори команду |
| Порт зайнятий | закрити інший монітор (Ctrl+]) |
| Дивні помилки збірки | перевірити, що поточна тека це корінь репозиторію, а не Desktop |

## Прошивка готовим файлом (без ESP-IDF, для демо)
Після `idf.py build` потрібні файли з `build/`: `bootloader/bootloader.bin`,
`partition_table/partition-table.bin`, `focusdesk.bin`. Повна команда виводиться в кінці
`idf.py build` (рядок `Project build complete ... python -m esptool ...`).

## Відомо
- Плата має 16 МБ flash, а проєкт збирається під 2 МБ (попередження при старті). Потрібне
  окреме рішення в `sdkconfig.defaults` (`CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`), узгодити з D.
- Радар: на ESP32 RX = GPIO18, TX = GPIO21 (схема A підписана з боку радара).
