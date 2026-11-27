# Freelancer Decomp для Linux

Нативный Linux-порт восстановленных реверс-инжинирингом клиента и движка
**Freelancer** (2003). Основная сборка — **i686** (32 бита). Сборка
**amd64** экспериментальная. GitHub Actions упаковывает её под именем
`Freelancer-Linux-amd64-experimental.AppImage`.

Для запуска нужны данные из вашей копии Freelancer.

[English](README.md) · [Документация](docs/ru/README.md)

## Запуск из AppImage

Для сборки i686 нужен Vulkan-драйвер с поддержкой 32-битных приложений.
Импортируйте данные из оригинального ISO или со смонтированного диска.
Установщику нужны Python 3, libarchive, libunshield и GNU UnRTF. Для показа
лицензии используется Zenity.

```sh
chmod +x Freelancer-Linux-i686.AppImage
./Freelancer-Linux-i686.AppImage --install-data /путь/к/Freelancer.iso
./Freelancer-Linux-i686.AppImage
```

Если данные уже подготовлены, укажите `--data /путь/к/игре/DATA`.

В GNOME Wayland оформление окон обеспечивает GTK-плагин libdecor той же
разрядности, что и игра. В Debian 13 для сборки i686 это пакет
`libdecor-0-plugin-1-gtk:i386`.

## Сборка из исходников

Установите CMake 3.27+, Ninja, Clang, multilib C/C++, pkg-config, Python 3,
LLVM RC/LLD, ресурсные заголовки MinGW и Zenity. Нужны dev-пакеты **i386** для
SDL3, SDL3_image, Expat, FreeType, Fontconfig, mpg123 и FFmpeg (`libavformat`,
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

- Giperion — автор [Freelancer Decomp][original], исходного проекта этого
  форка.
- [Mike Kozlov (Maclay74)][maclay74] — переносимые замены ассемблерного кода.
- [Ray Hague (darkoned12000)][darkoned12000] — платформенный слой и сборка под
  Linux.
- [Rik Schreurs (Cellcote)][cellcote] — улучшения сборки и адаптации под amd64.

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
