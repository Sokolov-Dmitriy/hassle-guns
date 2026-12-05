# Прицелы и 3D-скины (`sokolovds.guns`)

Мод для Hassle Workshop с каталогом из **520 обычных прицелов**, **12 снайперских сеток** и **24 универсальных 3D-скинов** для оружия.

## Возможности
- Визуальная галерея превью прямо в игре (`/ws_sokolovds_guns_open` или кнопка «Каталог прицелов» на вкладке **МОДЫ**).
- Лёгкая загрузка: сначала скачивается только `assets/catalog.json` и компактные спрайт-атласы превью, а полноразмерные PNG догружаются по клику с `raw.githubusercontent.com` (`master`) и кэшируются локально в папке данных мода.
- **Прицелы** (`crosshair_set`):
  - **Основной** (`WS_CROSSHAIR_DEFAULT`)
  - **Прицел убийства** (`WS_CROSSHAIR_KILL`)
  - **Снайперка** (`WS_CROSSHAIR_SNIPER`, `1920×1080`)
  - **По оружию** (`WS_CROSSHAIR_WEAPON`: Deagle `24`, M4 `31`, AK-47 `30`, Shotgun `25`, MP5 `29`, Rifle `33`)
- **3D-скины оружия** (`weapon_skin_set`, 15 видов оружия: Deagle, AK-47, M4, Sniper, Shotgun, SPAS-12, MP5, Colt 45, Silenced, Uzi, Tec-9, Rifle, Нож, Катана, Бита).
- Избранное для прицелов, фильтр «Скачанные», переключение фона превью (`Тёмный` / `Светлый` / `Игровой`) и настройка размера прицела (`16..256 px`).

## Локальная сборка и тесты
```bat
cmake --preset x64-release
cmake --build --preset release
ctest --preset release-tests --output-on-failure
```
