# Прицелы (`sokolovds.guns`)

Мод для Hassle Workshop с каталогом из **520 обычных** и **12 снайперских** прицелов.

## Возможности
- Визуальная галерея превью прямо в игре (`/ws_sokolovds_guns_open` или кнопка «Каталог прицелов» на вкладке **МОДЫ**).
- Лёгкая загрузка: сначала скачивается только `assets/catalog.json` (~36 КБ) и два спрайт-атласа превью (~610 КБ суммарно), а полноразмерные PNG догружаются по клику с `raw.githubusercontent.com` и кэшируются локально в папке данных мода.
- Слоты замены через SDK `crosshair_set`:
  - **Основной** (`WS_CROSSHAIR_DEFAULT`)
  - **Прицел убийства** (`WS_CROSSHAIR_KILL`)
  - **Снайперка** (`WS_CROSSHAIR_SNIPER`, `1920×1080`)
  - **По оружию** (`WS_CROSSHAIR_WEAPON`: Deagle `24`, M4 `31`, AK-47 `30`, Shotgun `25`, MP5 `29`, Rifle `33`)
- Избранное, фильтр «Скачанные», переключение фона превью (`Тёмный` / `Светлый` / `Игровой`) и настройка размера прицела (`16..256 px`).

## Локальная сборка и тесты
```bat
cmake --preset x64-release
cmake --build --preset release
ctest --preset release-tests --output-on-failure
```
