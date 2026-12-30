# OBS Shadertoy

Локальный источник OBS для шейдеров в формате Shadertoy. Интернет для воспроизведения не нужен.

Плагин собирает кадр через ANGLE и отдаёт его в OBS как shared D3D11-текстуру.

## Лицензия

Код плагина распространяется по лицензии MIT. Текст лицензии лежит в файле `LICENSE`.

Папка `shaders/christmas-tree` и её копия в `data/shaders/christmas-tree` содержат Christmas Tree Star (`wtd3D4`) и локальные текстуры. Этот шейдер и медиа остаются под CC BY-NC-SA 4.0, см. `LICENSE.txt` в этой папке.

## Требования

- Windows
- OBS Studio 33
- Для сборки: Visual Studio 2022, CMake, Windows SDK

Проверенная связка: OBS 33.0.3, Windows x64.

## Установка

Закройте OBS перед копированием файлов.

1. Соберите плагин или возьмите уже собранный `obs-shadertoy.dll`.
2. Создайте каталог:

```
C:\ProgramData\obs-studio\plugins\obs-shadertoy\
```

3. Скопируйте туда:

```
C:\ProgramData\obs-studio\plugins\obs-shadertoy\obs-shadertoy.dll
C:\ProgramData\obs-studio\plugins\obs-shadertoy\data\
```

Каталог `data` должен содержать `locale` и `shaders`.

4. Рядом с DLL положите ANGLE из установленного OBS:

```
C:\Program Files\obs-studio\core\obs-browser\libEGL.dll
C:\Program Files\obs-studio\core\obs-browser\libGLESv2.dll
```

Итоговая раскладка:

```
C:\ProgramData\obs-studio\plugins\obs-shadertoy\obs-shadertoy.dll
C:\ProgramData\obs-studio\plugins\obs-shadertoy\libEGL.dll
C:\ProgramData\obs-studio\plugins\obs-shadertoy\libGLESv2.dll
C:\ProgramData\obs-studio\plugins\obs-shadertoy\data\locale\
C:\ProgramData\obs-studio\plugins\obs-shadertoy\data\shaders\
```

5. Запустите OBS.
6. Добавьте источник **Shadertoy**.

Если OBS был открыт во время установки, перезапустите его: иначе источник не появится в списке.

## Использование

1. В свойствах источника укажите папку шейдера с файлом `shader.json`.
2. Задайте ширину и высоту внутреннего кадра.
3. При необходимости нажмите **Перезагрузить**.

По умолчанию источник открывает встроенную папку `christmas-tree`.

Готовые папки:

- `shaders/christmas-tree` — Christmas Tree Star (`wtd3D4`, TekF / Hazel Quantock, CC BY-NC-SA 4.0)
- `shaders/hello` — простой Image-шейдер
- `shaders/buffer-test` — проверка Buffer A с обратной связью

Внутреннее разрешение источника лучше ставить равным холсту OBS. Если кадр меньше холста, OBS растягивает его фильтром масштаба элемента сцены.

## Формат папки

- `shader.json` — имя, проходы Common, Image, Buffer A–D, Cubemap и каналы `iChannel0..3`
- `*.glsl` — код проходов
- `media/` — локальные текстуры и 6 граней cubemap (`name_0` … `name_5`)

Поддерживаются `sampler2D` и `samplerCube`, ping-pong буферы и обычные uniform'ы Shadertoy: `iResolution`, `iTime`, `iTimeDelta`, `iFrame`, `iFrameRate`, `iMouse`, `iDate`, `iChannelResolution`, `iChannelTime`.

Звук, видео, webcam и клавиатура в этой версии не поддерживаются.

## Сборка

Из корня репозитория:

```
cmake --preset windows-x64
cmake --build build_x64 --config RelWithDebInfo
```

Готовый DLL появляется здесь:

```
build_x64\rundir\RelWithDebInfo\obs-shadertoy.dll
build_x64\rundir\RelWithDebInfo\obs-shadertoy\ 
```

`obs-shadertoy\` рядом с DLL — это каталог `data` для установки.

CMake в Visual Studio 2022 обычно лежит здесь:

```
C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe
```

Если `cmake` не находится в `PATH`, вызывайте его по этому пути.
