# Freelancer Decomp для Linux

Linux-порт восстановленных реверс-инжинирингом клиента и движка **Freelancer** (2003).
Наша цель — полнофункциональная нативная сборка и работа игры на Linux с адаптацией под **amd64**.

Нужна собственная копия Freelancer: игровых данных (`DATA`) в репозитории нет.

English: [README.md](README.md). Документация: [docs/ru/README.md](docs/ru/README.md).

## Нативная Linux-сборка для разработки

Нужны CMake 3.27+, Ninja, Python 3, Clang, multilib C/C++, LLVM RC/LLD,
заголовки MinGW и dev-пакеты SDL3, SDL3_image, Expat, FreeType, Fontconfig
и libmpg123. Тесты также используют консольный энкодер LAME.
Для текущих Linux presets нативные библиотеки устанавливаются для i386.
Для подготовки лицензии нужен GNU UnRTF, для её показа — Zenity. GUI-тесты требуют
Xvfb, Xauth и библиотеки X11/XTest хостовой архитектуры.

```sh
cmake --preset linux-core
cmake --build --preset linux-core -j 4
ctest --preset linux-core --output-on-failure
build/linux-core/bin/freelancer --help
build/linux-core/bin/freelancer --data /путь/к/DATA --check-data
```

Для ASan/UBSan есть preset `linux-core-asan`. ELF-клиент и основные модули
линкуются; интеграция графики, звука и полный запуск игры ещё не закончены.
`--check-data` проверяет настройки и доступность обязательных файлов, без
старта игры. Linux использует только игровые данные, без retail EXE/DLL.

Рядом с `DATA/` должны лежать `EXE/newplayer.fl` с оригинального диска и
`EULA.txt`, полученный из дискового `EULA.RTF`. Для создания персонажа в
мультиплеере также нужен `EXE/mpnewcharacter.fl`. Регистр имён не важен.

```sh
python3 linux/tools/generate_eula_text.py --input /путь/к/EULA.RTF \
  --output /путь/к/игре/EULA.txt --unrtf "$(command -v unrtf)"
```

Тексты, инфокарточки и ресурсы интерфейса извлекаются с диска в
`RESOURCES/*.flres` рядом с `DATA/`. Установите Unshield и положите
`data1.hdr` и `data2.cab` рядом с `data1.cab`.

```sh
python3 linux/tools/prepare_game_resources.py --cabinet /путь/к/data1.cab \
  --data /путь/к/игре/DATA \
  --importer build/linux-core/linux/import-game-resources
```

Для готовой сборки замените `--importer …` на
`--appimage /путь/к/Freelancer-Linux-i686.AppImage`.

Полную установку из ISO или каталога смонтированного диска можно подготовить
одной командой. Без аргумента мастер предложит выбрать образ или папку.

```sh
./Freelancer-Linux-i686.AppImage --install-data /путь/к/Freelancer.iso
```

Для мастера нужны Python 3, libarchive (для ISO), libunshield и GNU UnRTF.
Установка сохраняется в `${XDG_DATA_HOME:-$HOME/.local/share}/freelancer/game`.
Параметр `--destination /путь/к/игре` задаёт другой новый каталог.

При импорте издания «Новый Диск» с каталогом `RUS/` устанавливаются
английские и русские данные. При графическом запуске клиент предложит
выбрать язык. Для прямого выбора используйте `--language en` или
`--language ru`. Если данные ранее импортированы только на английском,
импортируйте диск в новый каталог и укажите его `DATA/` через `--data`.

При запуске приоритет у `--data`, затем у `FREELANCER_DATA` и явно
изменённого `data path` из `freelancer.ini`. Со стандартным INI клиент
проверяет пользовательский XDG-каталог, системный путь
`-DFL_SYSTEM_GAME_DATA_ROOT=/путь/к/игре`, каталоги из `XDG_DATA_DIRS` и
соседний с `bin/` каталог `DATA`. Системный путь используется при запуске.

Нативная PCM-библиотека выводит звук через callback SDL3 и использует события
нативной синхронизации для кольцевых буферов независимо от рендера. Проверки используют
синтетические сэмплы и файловый драйвер SDL; они не доказывают звук в игре.
DirectSound-адаптер использует общий PCM runtime и явную COM-фабрику.
Отдельный синхронный ACM provider использует системный потоковый libmpg123.
Синтетические проверки покрывают побайтовый ввод MP3 и дочитывание PCM через
маленький буфер. Автоматический gapless trimming выключен: обрезкой encoder
delay/fact занимаются исходные потребители. Асинхронная конвертация и изменение
частоты не поддерживаются. SoundManager/SoundStreamer собираются с общими PCM/ACM
provider-библиотеками; проверены оба порядка загрузки, local/global symbol scopes
и обычное освобождение ресурсов. Проверены запуск устройства/потока, форматы
PCM/MP3-in-RIFF, точное число кадров и trim/fact. Нативный клиент запускает
аудиобэкенд после DATA/EULA и сохраняет его до конца исходной очистки при выходе.
При отсутствии устройства используется прежняя политика DALib без звука.
Тесты с полным исходным клиентом проверяют Source, Source3D и StreamedSource
на синтетических PCM/MP3, разделение стереоканалов и границу дальности звука.
Streaming seek/loops, движение пространственных источников и звук при реальном
прохождении ещё не проверены.
WAV-декодер
не требует устройства; прямой ALSA SDK необязателен, PulseAudio SDK не нужен.
Узкий backend на pthread/std не требует WinPR/FreeRDP. Ожидание потока
включает завершение TLS-деструкторов; event leases и атомарный WaitAll
сохраняют владение уведомлениями. Named/interprocess-синхронизация не реализована.

Нативная зависимость D3D8 — [DXVK](https://github.com/doitsujin/dxvk) с SDL3 WSI.
Команды получения закреплённых исходников и сборки приведены в
[английской инструкции](README.md#dxvk-source-dependency).
Скрипт `linux/tools/build_dxvk.py` требует Python 3.12+, Meson, GCC/G++ multilib,
pkg-config и i386 SDL3 dev/runtime. Он проверяет семь исходных SHA, создаёт
отдельное дерево и записывает логи, exit codes и хеши. Для запуска нужны Vulkan
и совместимый драйвер. Скрипт применяет два локальных патча управления COM
и подключения общей C++ runtime; их лицензия и описание находятся
[рядом с патчами](linux/patches/dxvk/README.txt).
Параметр `FL_DXVK_D3D8_LIBRARY` включает настоящий тест SDL/Vulkan устройства;
команда приведена в английской инструкции. Он проверяет state blocks,
GPU clear/readback, Present и Reset. Тот же параметр собирает настоящий
`libRP8.so` со строгой линковкой и проверяет его DACOM-фабрику, интерфейсы и
время жизни объекта. D3DX-адаптер поддерживает DDS/BMP/TGA/PPM и PNG/JPEG
через SDL3_image. Проверки сравнивают пиксели с независимыми fixtures, сохраняют
наличие альфа-канала, проверяют выбор формата текстуры и PNG save/reload. Тест `native-rp8-frame` проверяет настоящие RP8 texture upload,
alpha test/blend, глубину, вершинный туман, world/view/projection transforms,
чтение пикселей, Present и resize/reset без игровых данных. Сцены, меню и
интеграция звука ещё открыты.
Sanitizer-проверка завершения GPU остаётся красной: оба GPU-теста сообщают
об утечках с местами выделения в Mesa llvmpipe после выгрузки драйвера.
Место выделения само по себе не доказывает, кто обязан освобождать память.
Общих подавлений утечек из фабрик или драйвера нет.

## Исторические инструкции Windows-сборки upstream

Этот форк предназначен для Linux. Проекты Windows из upstream ожидали
исходники оригинальных ресурсов, которые в этой ветке больше не хранятся.

1. **Склонировать** репозиторий.
2. **Добавить данные игры:** скопировать папку `DATA` установленного Freelancer (или мода) в
   корень репозитория, рядом с `src`, так чтобы `DATA\` и `DATA_EXTRA\` лежали рядом.
3. **Добавить DirectX 8.1 SDK:** скачать
   [DirectX 8.1 SDK (Final)](https://archive.org/details/dx81sdk_full), установить или распаковать
   его и скопировать папки `include` и `lib` в папку `dx8` в корне репозитория (должны существовать
   `dx8\include\d3d8.h` и `dx8\lib\d3d8.lib`). Используются только заголовки и библиотеки; другое
   место можно указать через `/p:Dx8SdkDir=<путь>`.
4. **Собрать конфигурацию Release** решения `src\Freelancer.sln` (`Release|Win32`) в Visual Studio
   или из Developer Command Prompt:

   ```
   msbuild src\Freelancer.sln -t:Build -p:Configuration=Release -p:Platform=Win32
   ```

Результат попадает в `bin\`, где уже лежат файлы конфигурации (`DACOM.INI`, `freelancer.ini`,
`FLConfigDatabase.txt`). Для эталонной Windows-сборки положить `NewPlayer.fl` и
`MPNewCharacter.fl` в `bin\`, `EBUEula.dll` и `EULA.RTF` в корень репозитория,
а `gundll.dll` для списка серверов GUN — в `EXE\`. Запускать `bin\freelancer.exe`
**из папки `bin`** (пути к библиотекам и данным отсчитываются от неё).

### Требования

- Visual Studio 2022 (platform toolset v143) с нагрузкой *Разработка классических приложений на
  C++*, компонентом *C++ MFC для последних средств сборки v143 (x86 и x64)* (нужен `FLServer`) и
  Windows 10/11 SDK. Всё собирается 32-битным (`Win32`).
- Для Debug-сборок (`bin_debug\`) нужен ещё Python 3 в `PATH`: шаг после сборки копирует
  конфигурацию из `bin\`.

### Необязательные возможности

Возможности, которых нет в оригинале, включаются свойствами сборки в
`src/Freelancer.Diagnostics.props` (они же — на странице свойств VS *Freelancer diagnostics*) или
`/p:<Имя>=0|1` в командной строке MSBuild:

| Свойство | По умолчанию | Что делает |
|---|---|---|
| `FreelancerWidescreenSupport` | 1 | Широкоформатные режимы экрана (Hor+) и раскладка HUD |
| `FreelancerWalkMode` | 1 | Ходьба Трентом по помещениям баз ([docs/ru/walk_mode.md](docs/ru/walk_mode.md)) |
| `FreelancerRp9` | 0 | `RP9.dll` — рендер на Direct3D 9 с объёмными туманностями ([docs/ru/re/rp9.md](docs/ru/re/rp9.md)); нужен [DirectX SDK (June 2010)](https://www.microsoft.com/en-us/download/details.aspx?id=6812) и `DirectX9` в `bin\DACOM.INI` |
| `FreelancerBetaLabel` | 0 | Надпись «Beta» в углу экрана |
| `FreelancerEnableTickProfile` | 0 | Экранный профайлер кадра |

## Структура репозитория

```
src\          решение Visual Studio (Freelancer.sln) — весь исходный код
bin\          результат Release-сборки + файлы конфигурации
DATA_EXTRA\   собственные данные порта (шейдеры RP9, volumetric.ini) рядом с DATA игры
docs\         документация (английская; русский перевод — в docs\ru)
```

## Лицензия

Исходный код Freelancer Decomp передан в общественное достояние по лицензии
[The Unlicense](LICENSE). Это не распространяется на сторонний код и файлы в репозитории:
вендорные библиотеки в `src\` (`src\zlib\vendor`, `src\qhull\vendor`) остаются под своими
лицензиями. Файлы оригинальной игры пользователь предоставляет отдельно.

## Благодарности

- [FreelancerDecomp/Freelancer-Decomp](https://github.com/FreelancerDecomp/Freelancer-Decomp)
  — оригинальный проект восстановления игры и движка.
- [Maclay74/freelancer-remaster](https://github.com/Maclay74/freelancer-remaster)
  ([PR #5 в оригинальный проект](https://github.com/FreelancerDecomp/Freelancer-Decomp/pull/5))
  — переносимые замены ассемблерного кода.
- [darkoned12000/Freelancer-Native-Linux](https://github.com/darkoned12000/Freelancer-Native-Linux)
  — наработки платформенного слоя и сборки под Linux.
- [Cellcote/Freelancer-Decomp](https://github.com/Cellcote/Freelancer-Decomp)
  — улучшения сборки, переносимые библиотеки и адаптации под amd64.
- [Librelancer](https://github.com/Librelancer/Librelancer) — архитектурный ориентир.
- [dr_libs](https://github.com/mackron/dr_libs) — исходники dr_mp3 под MIT-0
  для нативного декодирования MP3; подключение аудиотракта ещё продолжается.

Заголовки [MinGW DirectX](third_party/directx-headers) сохраняют исходные copyright notices
и лицензию LGPL-2.1-or-later; тексты лицензий находятся в том же каталоге.

## Поддержать оригинальный проект

Если хотите поддержать работу над Freelancer Decomp, буду рад донату:

| Валюта (сеть) | Адрес |
|---|---|
| USDT (BEP20) | `0x3bedb75137d850b8f24a42f488459a6a94489105` |
| USDT (TRC20) | `TZA2s2A7m8rCuXgDsMJs7XhyoZmX7BBc6j` |
| Bitcoin (BTC) | `1JooBx2a86hNhqdU7uYiKAfxaHVHBqD1wV` |
| ETH (ERC20) | `0x3bedb75137d850b8f24a42f488459a6a94489105` |

Отправляйте только указанную в строке валюту и только через указанную рядом сеть.

## Контакты оригинального проекта

- Discord: `@Giperion`
- Email: [gipdereline@gmail.com](mailto:gipdereline@gmail.com)
