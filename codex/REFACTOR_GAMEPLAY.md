# Отделить тестовую сцену от движка

План ведётся по правилам codex/PLANS.md.

## Цель

Имена объектов больше не меняют поведение сцены. В Sandbox тестовые анимации и толчок сферы задаёт Lua. При выходе из Play редактор возвращает исходные данные.

## Ход работы

- [x] 13.12.2026 19:57 MSK. Проверены состояния, сцены, модули Lua и точки входа.
- [x] 13.12.2026 20:02 MSK. Ввод перенесён в Sandbox, скрипты подключены. Проверены ссылки и все 444 вращающихся куба.
- [x] 13.12.2026 20:05 MSK. Реализованы замена мира, отложенное восстановление и переключатели редактора. Проверены ветви обработки результата загрузки.
- [x] 13.12.2026 20:09 MSK. Собраны Debug x64 и ScriptingChecks. В первом прогоне завершены 12 проверок.
- [x] 13.12.2026 20:12 MSK. В проверке сравнивается фактический путь до и после ошибки. Генератор Release проверен на отдельной паре сцен. Удалены два подтверждённых вспомогательных скрипта из build/.
- [x] 13.12.2026 20:13 MSK. Повторная сборка Debug x64 и 47 проверок ScriptingChecks прошли.
- [x] 13.12.2026 20:16 MSK. Восстановлена сборка ScriptingEditorChecks по имени в решении Visual Studio. Все четыре группы проверок редактора прошли.

## Наблюдения и открытия

BindDemoSceneEntities выбирал объекты по восьми именам. В scene_test.json нет скриптов. Оба файла wave_*.lua нужны арене и её префабу. World::Clear заново выдаёт номера с 1, а PhysicsSystem сохранял контакты между мирами. Флажок редактора перезаписывал F3. Play перезаписывал файл в Assets/Scenes.

## Журнал решений

13.12.2026, Codex. Перенести эффекты в Lua по согласованию с пользователем. Оставить настройки контроллера в ECS. Lua подаёт команды, физика исполняет их на фиксированном шаге. Вместо SpinComponent использовать вращение Transform из Lua в тех же сценах и в Tools/SceneGenerator/SceneGenerator.cpp. Снимок Play хранить в памяти, чтобы исключить подмену сцены служебным файлом.

## Итоги

Имена больше не влияют на симуляцию. Персонаж движется и прыгает по командам Lua. Снимок Edit восстанавливается в памяти. Удалён неиспользуемый прототип MainMenuState. Первая проверка выявила разное представление разделителей в тестовом пути. ResourceManager нормализует путь. Исправлено сравнение в тесте. Изображение DX12, сборка Release движка и Tracy не проверялись.

## Контекст

Sandbox/src/SandboxApp.cpp запускает LoadingState, затем EditorState и вложенный GameplayState из UwU_Engine/src/Engine/GameState/States/. Редактор вызывает FixedUpdate для физики и Update для Lua. Асинхронный запрос публикуется в ApplyPendingSceneLoad на основном потоке.

## Этапы реализации

1. В GameplayState.cpp и .h убрать генератор сцены, привязки по тегам и дублирование статистики. В Sandbox/src/Assets/Scenes/scene_test.json и scene_test_saved.json подключить модули из Sandbox/src/Assets/Scripts/. Проверить ссылки и отсутствие имён в коде движка.
2. В EditorState.cpp и .h использовать состояние отладки GameplayState. В UwU_Engine/src/Engine/ECS/SceneSerializer.cpp выделить снимок, в UwU_Engine/src/Engine/Physics/PhysicsSystem.cpp сбросить контакты при замене мира. Проверить пути успеха и ошибки загрузки.
3. Дополнить UwU_Engine/tests/ScriptingChecks.cpp регрессиями, собрать Sandbox и проверку. Убедиться, что общий код не зависит от тестовых тегов.

## Команды и действия

Из корня в PowerShell, существующая конфигурация Debug x64 без Tracy. Поиск должен быть пуст, сборка и проверка должны вернуть 0.

    rg 'SpinComponent|BuildDemoScene|BindDemoSceneEntities|PushSphere|Player child triangle|Auto spinner' UwU_Engine/src
    cmake -S . -B build/Debug -G "Visual Studio 18 2026" -A x64 -DUWU_ENABLE_TRACY=OFF
    cmake --build build/Debug --config Debug --target Sandbox ScriptingChecks --parallel 4
    & './bin/Debug-x64/Sandbox/ScriptingChecks.exe' './Sandbox/src/Assets'
    cmake --build build/Debug --config Debug --target ScriptingEditorChecks --parallel 4
    & './bin/Debug-x64/Sandbox/ScriptingEditorChecks.exe' './Sandbox/src/Assets'

Для проверки генератора из корня в PowerShell, Release x64. Использовать пустой отдельный каталог. Во вращающейся сцене ожидается 4000 модулей rotate.lua, в статической — 0.

    cmake --build build/SceneGenerator --config Release --target SceneGenerator
    $testDir = New-Item -ItemType Directory -Path build/refactor-scene-check
    Copy-Item Sandbox/src/Assets/Scenes/test_cubes_spin_z.json -Destination $testDir.FullName
    & './build/SceneGenerator/Release/SceneGenerator.exe' $testDir.FullName 4000

## Проверка и приёмка

В Sandbox открыть scene_test.json, переименовать сферу, запустить Play и нажать F. Сфера движется и катится даже после переименования. Раньше поиск по имени терял объект при загрузке изменённой сцены. F3 меняет Debug Draw. Edit возвращает исходные координаты. В script_wave_arena.json пробел активирует импульс. В test_cubes_40_spin_z.json кубы вращаются.

## Повторный запуск и восстановление

Проверка работает на временных копиях. Для ручной проверки использовать копии сцен в выходном каталоге. После исправления ошибки сборки продолжить с незавершённого этапа.

## Подтверждения результата

Генератор выдал по 4001 объекту, включая камеру. Скрипты назначены 4000 вращающимся кубам, из них 2000 с положительной скоростью. У статических кубов скриптов нет. Проверено наличие 16 уникальных ресурсов в изменённых сценах и арене. ScriptingChecks вернул 0 и вывел 47 PASS. ScriptingEditorChecks подтвердил сохранение wave_size=5, 20 перезагрузок, три цикла Play/Edit и завершение фоновой загрузки.

## Интерфейсы и зависимости

ScriptSystem::Impl::Bind в UwU_Engine/src/Engine/Scripting/ScriptSystem.cpp предоставляет Lua операции над компонентами живой сущности. Скрипты получают временный идентификатор, который теряет силу после смены мира. Ресурсы загружает ResourceManager через JobSystem.

UwU_Engine/src/Engine/Scripting/ScriptSystem.h принимает в Update дополнительный параметр const PhysicsSystem* physics = nullptr. GameplayState передаёт его на время вызова. Движение и запрос прыжка хранятся в PlayerControllerComponent до обработки PhysicsSystem::FixedUpdate. В UwU_Engine/src/Engine/ECS/SceneSerializer.h метод static SceneAsset Capture(const World&) создаёт снимок для EditorState. В UwU_Engine/src/Engine/Physics/PhysicsSystem.h метод void ResetScene() очищает состояние между мирами.

13.12.2026 20:00 MSK. Учтено уточнение пользователя об удалении SpinComponent и управлении персонажами через Lua.

13.12.2026 20:10 MSK. Для проверки неудачной загрузки сравниваются состояния до и после запроса. Повторный запуск согласован с пользователем.

13.12.2026 20:16 MSK, Codex. После MSB1009 перенесён EXCLUDE_FROM_ALL с каталога в корневом CMakeLists.txt на обе цели в UwU_Engine/tests/ScriptingEditorChecks/CMakeLists.txt. Проекты проверок видны в Visual Studio и пропускаются обычной сборкой.
