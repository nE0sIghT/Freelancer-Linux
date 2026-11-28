# Freelancer для Linux

Нативный Linux-порт [Freelancer-Decomp][original], открытого проекта под
лицензией [The Unlicense](LICENSE). Основная сборка — **i686** (32 бита).
Сборка **amd64** экспериментальная.

Для запуска нужны данные из вашей копии Freelancer.

[English](README.md) · [Документация](docs/ru/README.md)

## Запуск из AppImage

Для обычной игры скачайте `Freelancer-Linux-i686.AppImage`. Ему нужен
Vulkan-драйвер с поддержкой 32-битных приложений. Для проверки 64-битной
сборки в релизе есть `Freelancer-Linux-amd64-experimental.AppImage`.
[Релизы на GitHub](https://github.com/nE0sIghT/Freelancer-Linux/releases).

```sh
chmod +x Freelancer-Linux-i686.AppImage
./Freelancer-Linux-i686.AppImage
```

В лаунчере нажмите **Install game data from ISO…** или выберите готовый
каталог `DATA` через **Browse…**. Выберите язык и параметры экрана, затем
запустите игру. Зависимости установщика и параметры командной строки
описаны в [руководстве по подготовке игровых данных](docs/building-linux.md#prepare-game-data-and-launch).

## Скриншоты

<img src="docs/screenshots/main.png" alt="Главное меню Freelancer" width="49%"> <img src="docs/screenshots/fly.png" alt="Полёт мимо планеты" width="49%">

<img src="docs/screenshots/launcher.png" alt="Настройки лаунчера Freelancer для Linux" width="320">

## Ключевые особенности

- **Нативные клиент и движок для Linux:** ELF-библиотеки, окно и ввод через
  SDL3, рендеринг Vulkan через нативный DXVK, без Wine и игровых DLL оригинала.
- **Лаунчер.** Импорт игровых данных из оригинального ISO, выбор языка,
  разрешения и режима окна, настройки MSAA, анизотропной фильтрации, VSync
  и лимита кадров.
- **Широкие и сверхширокие экраны.** Камера и HUD учитывают пропорции экрана,
  разрешение меняется в игре, а боковые полосы на сверхшироких экранах
  сохраняют кадрирование сюжетных сцен на движке.
- **Опциональные HD-компоненты.** Лаунчер скачивает графику HD Edition 0.7.1.
  Улучшенная музыка, HD-ролики, исправление сцены Gas Miner в главном меню,
  данные дальности отображения и правки английских текстов подключаются
  отдельно. Отключённые компоненты остаются в кеше, откуда
  их можно удалить через лаунчер. Игровые ресурсы хранятся вне AppImage.
- **Нативная постобработка.** Адаптированный пресет HD Edition через vkBasalt
  с отдельными настройками эффектов, в том числе свечения (bloom) и резкости CAS.
- **Дальность и детализация.** Отдельные настройки на основе flplusplus
  доступны в лаунчере.
- **Опциональные улучшения FLSharp.** Подписи точек маршрута, требования к
  репутации, клавиши копирования и вставки, цвета курсора для группы и запросов
  торговли, улучшенное предпрослушивание звука, источники света на корабле игрока,
  анимации установленного оружия, вспышки и звук многоствольного оружия.
  [Все опции FLSharp](docs/ru/hd_edition.md#графика-и-интерфейс).
- **Английские и русские данные:** текстовые ресурсы читаются как данные;
  HD-версия основного интро для русской установки сохраняет оригинальный звук.
- **Движок и интерфейс.** Движение камеры с учётом времени кадра, плавные
  изменения громкости и стереопанорамы, исправления текста HUD и навигации.
- **Сетевая игра по LAN и выделенный Linux-сервер.** Подключайтесь к серверу
  из игры или запускайте свой через `flserverd` без графического интерфейса.
  [Руководство по запуску сервера](docs/building-linux.md#dedicated-server).
- **Поставка в AppImage.** В образ входят зависимости игры и компоненты
  оформления окон в GNOME Wayland.

Источники, атрибуция и ограничения описаны
в [руководстве по HD-возможностям](docs/ru/hd_edition.md).

## Сборка из исходников

Установите CMake 3.27+, Ninja, Clang, multilib C/C++, pkg-config, Python 3,
LLVM RC/LLD, ресурсные заголовки MinGW и Zenity. Нужны dev-пакеты **i386** для
SDL3, SDL3_image, GTK3, Expat, FreeType, Fontconfig, mpg123 и FFmpeg (`libavformat`,
`libavcodec`, `libavutil`, `libswscale`, `libswresample`).

[Соберите нативный DXVK](docs/building-linux.md#build-dxvk), затем соберите
клиент через CMake.

```sh
dxvk_lib="$PWD/build/dxvk-native-i686/install/lib"
cmake --preset linux-core -DBUILD_TESTING=OFF \
  -DFL_DXVK_D3D8_LIBRARY="$dxvk_lib/libdxvk_d3d8.so"
cmake --build --preset linux-core --parallel
```

[Руководство по сборке для Linux](docs/building-linux.md) описывает запуск из
исходников, подготовку данных и проверки для разработчиков.

## Благодарности

- Giperion — автор [Freelancer-Decomp][original], исходного проекта этого
  форка.
- [Mike Kozlov (Maclay74)][maclay74] — переносимые замены ассемблерного кода.
- [Ray Hague (darkoned12000)][darkoned12000] — платформенный слой и сборка под
  Linux.
- [Rik Schreurs (Cellcote)][cellcote] — улучшения сборки и адаптации под amd64.
- [Участники Freelancer: HD Edition](https://github.com/FLHDE/freelancer-hd-edition)
  — опциональные HD-ресурсы и исправления.
- [BC46 (FLSharp)](https://github.com/BC46/FLSharp) и
  [Callum McGing и участники flplusplus](https://github.com/TheStarport/flplusplus)
  — функции, адаптированные для нативного клиента. [Источники и атрибуция](docs/ru/hd_edition.md).

## Лицензия

[The Unlicense](LICENSE). Сторонние компоненты сохраняют свои лицензии.

## Поддержать порт

- BTC — `bc1q3qmyy5wx8antx2e44lrr4fv9h3z8hs4x7jlnat`
- EVM — `0x6b513f6853003726502ec258351fcf6b82336d49`
- [Boosty](https://boosty.to/ne0sight/donate)

[original]: https://github.com/FreelancerDecomp/Freelancer-Decomp
[maclay74]: https://github.com/Maclay74/freelancer-remaster
[darkoned12000]: https://github.com/darkoned12000/Freelancer-Native-Linux
[cellcote]: https://github.com/Cellcote/Freelancer-Decomp
