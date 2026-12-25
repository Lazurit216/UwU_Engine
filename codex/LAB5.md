# ЛР 5. Проверка релиза UwU Engine

## Тестировщику

1. В [Releases](https://github.com/Lazurit216/UwU_Engine/releases) выберите указанный тег. Скачайте Game.zip из Assets и распакуйте в пустую доступную для записи папку вне репозитория. Нужны Windows 10/11 x64, DirectX 12 и Microsoft Visual C++ Redistributable v14 x64.
2. Запустите «UwU Engine.exe» из этой папки без отладчика. В сцене scene_test.json нажмите Play. В опубликованных lab5-v1 и lab5-v2 Play включается автоматически. Стрелки двигают Shiba, пробел вызывает прыжок. При штатном закрытии крестиком остаются только логи.
3. Сохраните работу. В Play нажмите Divide by zero справа на верхней панели. В узком окне откройте Crash tests. В lab5-v1 и lab5-v2 кнопка называется «Деление на ноль». Ожидается завершение с исключением 0xC0000094. Кнопка Access violation вызывает ошибку доступа к памяти 0xC0000005.
4. Передайте разработчику приватно всю новую папку CrashReports/<reportId> из рабочего каталога запуска. В ней должны быть crash.dmp, report.json, session.log и client.log. Дамп может содержать данные из памяти процесса. Не публикуйте его в Issues.

## Разработчику

В lab5-v3 доступны Divide by zero и Access violation. В lab5-v4 добавлена Assertion failure. Она вызывает исключение 0xC0000420 в Play. Для сравнения двух релизов используйте Divide by zero.

Сопоставьте buildId из report.json с описанием релиза, проверьте sha по build.json обоих ZIP. Скачайте Game.zip и Symbols.zip именно этого релиза. Распакуйте отдельно в C:\Lab5\A\Game и C:\Lab5\A\Symbols, повторите для B. A — ранняя версия. Возьмите исходники соответствующего SHA в отдельной папке через git worktree add --detach C:\Lab5\src-A <SHA>.

Откройте свежий дамп в Visual Studio после окончания процесса. Укажите папки Game и Symbols для модулей и символов, выберите Native Only. Покажите исключение, аварийный поток и кадр UwU_Engine::DemoDivideByZero в EditorState.cpp с номером строки. Если IDE запрашивает исходник, укажите файл из src-A. Сравните с последним action в session.log.

Для автоматической проверки нужны PowerShell 7 и Debugging Tools for Windows x64 из Windows SDK (cdb.exe и symstore.exe). Выполняйте из корня репозитория. Скопируйте дампы деления на ноль каждой версии в C:\Lab5\A.dmp и B.dmp.

    ./Tools/IndexSymbols.ps1 -Symbols C:\Lab5\A\Symbols,C:\Lab5\B\Symbols -Store C:\Lab5\Store
    ./Tools/CheckStack.ps1 -Dump C:\Lab5\A.dmp -Bin C:\Lab5\A\Game -Symbols C:\Lab5\Store
    ./Tools/CheckStack.ps1 -Dump C:\Lab5\B.dmp -Bin C:\Lab5\B\Game -Symbols C:\Lab5\Store

В обоих случаях путь к хранилищу один. Ожидается PASS с функцией, файлом и строкой. Для отрицательного примера оставьте ранние дамп и бинарники. Укажите только чужие символы без кэша и PDB в Game. Должна быть ошибка отсутствия кадра и ненулевой код.

    pwsh -File Tools/CheckStack.ps1 -Dump C:\Lab5\A.dmp -Bin C:\Lab5\A\Game -Symbols C:\Lab5\B\Symbols

## Сборка и сдача

В PowerShell 7 из корня с Visual Studio 2026 C++, Windows SDK и CMake 4.2+ выполните команды ниже. Обычная сборка без UWU_CRASH_DEMO не выводит аварийные кнопки.

    cmake -S . -B build/Lab5 -G "Visual Studio 18 2026" -A x64 -DUWU_ENABLE_TRACY=OFF -DUWU_CRASH_DEMO=ON "-DUWU_BUILD_SHA=$(git rev-parse HEAD)" "-DUWU_BUILD_ID=local-$(git rev-parse --short HEAD)"
    cmake --build build/Lab5 --target ReleaseFiles --config Release --parallel 4
    ./Tools/PackRelease.ps1
    ./Tools/SmokeRelease.ps1 -Zip build/Lab5/Game.zip

Push в crash_report запускает проверку. Тег lab5-* запускает сборку самого тега и публикацию после успешной проверки. Если остался черновик, проверьте его и устраните причину сбоя до повторной публикации. Не смешивайте файлы разных попыток.

Перед сдачей передайте ссылки на оба релиза и инструкцию. Заранее подготовьте B.dmp. На демо покажите шаг Smoke test extracted Game.zip в Actions. Запустите B и штатно закройте. Получите от преподавателя отчёт из A, найдите релиз по buildId и разберите дамп. Повторите в A то же действие из лога. Сравните исключение и строку, покажите два разных reportId и оба каталога. Затем покажите подбор символов и отрицательную проверку.
