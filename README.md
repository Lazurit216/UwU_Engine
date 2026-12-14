# UwU_Engine
Educational game engine project

## Сцена и префабы

**Play** на панели сцены запускает симуляцию. **Edit** возвращает сцену к состоянию перед запуском.

В **Assets** выберите **Tree** для дерева папок или **Explorer** для сетки. Один клик выделяет файл. Двойной клик загружает сцену, открывает префаб в **Inspector** или запускает связанное приложение для другого файла. Правый клик даёт доступ к **Open File** и, для префаба в режиме редактирования, **Add to Scene**.

В **Inspector** измените **Lua behavior** или добавьте компонент через **Add Component**. Кнопки **Save** и **Discard** под заголовком сохраняют или отменяют правки префаба. Уже добавленные на сцену экземпляры остаются независимыми.

В [wave_target.json](Sandbox/src/Assets/Prefabs/wave_target.json) значения из [wave_target.lua](Sandbox/src/Assets/Scripts/wave_target.lua) переопределяются так

    "script": {
      "module": "Scripts/wave_target.lua",
      "fields": { "speed": 0.75, "arrival": 0.14 }
    }

Чтобы использовать значение по умолчанию из Lua, удалите ключ из `fields` или нажмите **Use Lua default**. При ошибке проверьте сообщение в **Assets** и **Console**. Для запуска из папки сборки редактор читает и сохраняет файлы рядом с Sandbox.exe. Под отладчиком с рабочей папкой Sandbox/src используются исходные ассеты.

## Управление персонажем из Lua

В инспекторе добавьте **Player Controller** и **Collider**. Контроллер использует Transform и динамический Rigidbody. В разделе **Lua behavior → Module** выберите `Scripts/player_controller.lua`. Настройте Move Speed и Jump Speed. В Play стрелки задают направление, пробел отвечает за прыжок. Пример есть в `Sandbox/src/Assets/Scenes/scene_test.json`.

Свой модуль сохраните в `Sandbox/src/Assets/Scripts/`. Для нового файла выполните **File → Rescan Assets**. Движок проверяет изменения Lua каждые 0,5 секунды. После успешной загрузки модуль появится в списке. Для каждого объекта можно назначить один модуль.

    local function control(ctx, self)
        local id = self.entity
        local x = ctx.input_down("PlayerMoveRight") and 1 or 0
        ctx.move(id, x, 0)
        if ctx.input_pressed("PlayerJump") then ctx.jump(id) end
    end

    return { on_start = control, on_update = control }

| Вызов | Поведение |
| --- | --- |
| `ctx.move(id, x, z)` | Задаёт движение до следующего обновления Lua. Длина направления ограничена единицей. Скорость по Y сохраняется. |
| `ctx.is_grounded(id)` | Проверяет опору по последнему завершённому шагу физики. |
| `ctx.jump(id)` | Возвращает `true`, если прыжок принят на ближайший шаг физики. Требуется опора. |
| `ctx.input_down(action)`, `ctx.input_pressed(action)` | Проверяют удержание и начало нажатия. Действия назначаются в `Sandbox/src/SandboxApp.cpp`. |
| `ctx.get_rotation(id)`, `ctx.set_rotation(id, r)` | Читают и меняют локальные углы Transform в радианах. Таблица `r` содержит `x`, `y`, `z`. |

В старых сценах с полем `spin` замените его на `"script": { "module": "Scripts/rotate.lua", "fields": { "speed_z": 1.5707963267948966 } }` для вращения на 90°/с. Для другой скорости умножьте число градусов в секунду на π/180. Если объект уже использует скрипт, добавьте вращение в его `on_update`.

При возврате в Edit редактор восстанавливает снимок из памяти. **Save Scene** сохраняет редактируемую сцену. F5 пишет отдельную копию с суффиксом `_saved`, F9 загружает её.
