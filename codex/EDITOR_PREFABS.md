# Управление сценой, просмотр ассетов и редактирование префабов

План ведётся по правилам codex/PLANS.md.

## Цель

Запускать Play со сцены, выбирать дерево или сетку папок в Assets, открывать файлы двойным кликом. Настраивать компоненты и поля Lua в Inspector с явным сохранением или отменой.

## Ход работы

- [x] (2026-12-13 21:23 Europe/Moscow) Проверены пути загрузки сцен, создания объектов из Lua и отрисовки Inspector.
- [x] (2026-12-13 21:24 Europe/Moscow) Сверены speed и arrival в JSON с Lua. Подключены проверка ключей и запись через временный файл.
- [x] (2026-12-13 21:33 Europe/Moscow) Подключены общий Inspector и оба режима Assets. Debug и проверка ImGui на копии сцены прошли.
- [x] (2026-12-13 21:36 Europe/Moscow) Проверены сохранение только изменённых свойств, защита черновика и отклонение семи ошибочных документов.

## Наблюдения и открытия

В Sandbox/src/Assets/Scripts/wave_target.lua объявлены speed и arrival. В Sandbox/src/Assets/Prefabs/wave_target.json был указан только module. Валидация полей уже есть в Runtime::Validate, но редактор открывал любой файл через OpenAssetFile.

Первая проверка завершилась на «missing UI item: Prefabs». Assets делит место с Console и Statistics. В проверке явно активируется вкладка Assets до кликов.

## Журнал решений

2026-12-13, Codex. Черновик хранится в отдельном World (наборе объектов и компонентов), чтобы его идентификаторы и удаление компонентов не затрагивали сцену. Использовать текущую схему script.fields и проверку Lua. Для записи использовать временный файл рядом с исходным.

2026-12-13, Codex. Сравнение исходного и текущего снимков позволяет переносить в документ только изменённые свойства. При этом числа сохраняют исходную точность и не появляются пропущенные значения по умолчанию.

## Итоги

Все действия проверены через ImGui без графического устройства, кроме запуска внешнего приложения. Внешний вид в окне DirectX 12 не проверялся.

## Контекст

В UwU_Engine/src/Engine/GameState/States/EditorState.cpp DrawEditorUi вызывает DrawSceneWindow, DrawInspector и DrawAssets. QueueSceneLoad передаёт запрос GameplayState. В UwU_Engine/src/Engine/Scripting/ScriptSystem.cpp Lua загружает префаб через SceneSerializer::ReadPrefab, проверяет скрипт и применяет ApplyPrefab.

## Этапы реализации

1. В UwU_Engine/src/Engine/ECS/SceneSerializer.cpp проверить ключи JSON, записывать проверенный снимок одного объекта. Сопоставить ключи примера и значения Lua. Ошибочные данные должны отклоняться до создания объекта.
2. В EditorState.cpp и EditorState.h разделить выбор объекта и черновик. Вынести Play в Scene Controls, отделить Add Component. Подключить переключатель и общие действия Assets. Сверить вызовы открытия и сохранения в обоих режимах, собрать Debug.

## Команды и действия

Из корня в PowerShell, Windows x64, готовый каталог Debug без Tracy. Сборка должна завершиться с кодом 0, проверка отступов без ошибок.

    cmake --build build/Debug --config Debug --target Sandbox
    git diff --check -- README.md Sandbox/src/Assets/Prefabs UwU_Engine/src/Engine/ECS/SceneSerializer.* UwU_Engine/src/Engine/GameState/States/EditorState.* UwU_Engine/src/Engine/Scripting

Отдельная проверка Tools/ScriptingEditorChecks/ScriptingEditorChecks.cpp собрана MSVC с объектами Debug движка. Заменены imgui_widgets.obj на сборку с IMGUI_ENABLE_TEST_ENGINE и lstate.obj на сборку с принудительным включением LuaStateHooks.h. Из корня для собранной проверки, ожидается два PASS и код 0.

    $env:PATH = "$PWD\bin\Debug-x64\Sandbox;$env:PATH"
    .\build\editor-prefabs-check\ScriptingEditorChecks.exe .\Sandbox\src\Assets --prefabs

## Проверка и приёмка

В Sandbox открыть Scenes/scene_test.json двойным кликом, переключить дерево и сетку, перейти в Prefabs. Одиночный клик выделяет wave_target.json. Двойной открывает Inspector. Изменить speed, добавить Collider, отменить и проверить исходные значения. Повторить с сохранением, открыть заново, через контекстное меню добавить на сцену. У копии должны быть новые значения. В копии JSON заменить speed на speeed, проверить сообщение и неизменное число объектов. Проверить Play и возврат в Edit.

## Повторный запуск и восстановление

Проверять на копиях ассетов. После ошибки сохранения исправить значение и повторить запись или отменить черновик. После ручной правки файла открыть заново.

## Подтверждения результата

На временной копии Scenes/script_wave_arena.json проверены клики и возврат из Play. В build/editor-prefabs-check/check.log получены строки

    PASS tree, explorer, discard, save, Lua fields, component and scene instance
    PASS Lua typo, duplicate key, scene double click, Play and Edit

## Интерфейсы и зависимости

В UwU_Engine/src/Engine/ECS/SceneSerializer.h добавлены Matches(const World&, const SceneAsset&) и SavePrefab(const std::filesystem::path&, const SceneAsset& initial, const SceneAsset& edited). EditorState хранит исходный снимок до сохранения или отмены. В UwU_Engine/src/Engine/Scripting/ScriptSystem.h метод ValidateScene(const SceneAsset&, std::string* error = nullptr) может вернуть описание ошибки редактору. Dear ImGui рисует окна, nlohmann/json разбирает документы.

2026-12-13. Уточнены проверка отдельной вкладки и сохранение исходных чисел по результатам проверки черновика.
