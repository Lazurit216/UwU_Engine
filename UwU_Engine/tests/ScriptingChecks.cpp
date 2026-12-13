#include "uwupch.h"
#include "Engine/ECS/Components.h"
#include "Engine/ECS/SceneSerializer.h"
#include "Engine/Input/InputManager.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Scripting/ScriptSystem.h"
#include "Engine/Events/KeyboardEvents.h"

using namespace UwU_Engine;
namespace fs = std::filesystem;

namespace
{
    void Check(bool ok, const std::string& label)
    {
        if (!ok) throw std::runtime_error(label);
        std::cout << "PASS " << label << '\n';
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("cannot open " + path.string());
        return {std::istreambuf_iterator<char>(f), {}};
    }

    void Write(const fs::path& path, const std::string& text)
    {
        std::ofstream file(path, std::ios::binary);
        file << text;
        if (!file) throw std::runtime_error("cannot write " + path.string());
    }

    struct Fixture
    {
        fs::path root, arena;
        ScriptSystem scripts;
        World world;
        InputManager input;
        SceneSerializer serializer;
        JobSystem jobs;

        explicit Fixture(const fs::path& assets)
        {
            root = fs::temp_directory_path() / std::format("uwu-lua-check-{}-{}", GetCurrentProcessId(), GetTickCount64());
            fs::create_directories(root / "Scenes");
            for (auto dir : {"Scripts", "Prefabs"}) fs::copy(assets / dir, root / dir, fs::copy_options::recursive);
            arena = root / "Scenes/arena.json";
            fs::copy_file(assets / "Scenes/script_wave_arena.json", arena);
            jobs.Initialize();
            scripts.Initialize(root, L"Assets/Shaders/Color.hlsl");
            input.BindAction("Pulse", {VK_SPACE});
            Load(arena);
        }

        ~Fixture()
        {
            scripts.Shutdown();
            jobs.Shutdown();
            std::error_code ignored;
            fs::remove_all(root, ignored);
        }

        void Load(const fs::path& scene)
        {
            scripts.EndPlay();
            SceneAsset data;
            std::string error;
            if (!serializer.Read(scene.string(), data, error) || !serializer.Apply(world, data, L"Assets/Shaders/Color.hlsl"))
                throw std::runtime_error("scene load: " + error);
        }

        void Tick(int frames, bool pulse = false)
        {
            for (int i = 0; i < frames; ++i)
            {
                input.BeginFrame();
                if (pulse)
                {
                    KeyReleasedEvent up(VK_SPACE);
                    KeyPressedEvent down(VK_SPACE);
                    input.OnEvent(up);
                    input.OnEvent(down);
                }
                scripts.Update(world, &input, 1.f / 60);
            }
        }

        void Reload(bool preserve = true)
        {
            scripts.RequestReload(&jobs, preserve);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
            do
            {
                scripts.ApplyPendingReload(world);
                jobs.CollectCompleted();
                if (!scripts.Status().starts_with("Preparing")) return;
                std::this_thread::yield();
            } while (std::chrono::steady_clock::now() < deadline);
            throw std::runtime_error("reload timed out");
        }
    };

    void CheckAutoReload(Fixture& f)
    {
        const auto module = f.root / "Scripts/wave_arena.lua";
        const auto source = Read(module);
        f.scripts.BeginPlay(f.world);
        f.Tick(70);
        auto* target = f.world.GetComponent<TransformComponent>(3);
        const auto* beacon = f.world.GetComponent<TransformComponent>(1);
        Check(target && beacon, "first wave spawned");
        target->x = beacon->x;
        target->y = beacon->y;
        target->z = beacon->z;
        f.Tick(1);
        const auto entities = f.world.GetEntities();
        Check(f.scripts.GameText().starts_with("Wave 1/3   Beacon 2 HP"), "beacon took one hit");

        auto edited = source;
        for (auto field : {"waves", "beacon_hp"})
        {
            const auto definition = edited.find(std::string(field) + " = { type");
            edited.replace(edited.find("default = 3", definition), 11, "default = 5");
        }
        Write(module, edited);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do
        {
            f.scripts.PollReload(f.world, &f.jobs);
            f.jobs.CollectCompleted();
            f.scripts.Update(f.world, &f.input, 0.f);
            if (f.scripts.GameText().starts_with("Wave 1/5   Beacon 4 HP")) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < deadline);
        Check(f.world.GetEntities() == entities && f.scripts.GameText().starts_with("Wave 1/5   Beacon 4 HP"),
            "saving Lua updates waves and HP in Play and preserves damage and targets");
    }

    void Run(Fixture& f, const fs::path& assets)
    {
        auto& s = f.scripts;
        auto& w = f.world;
        const auto module = f.root / "Scripts/wave_arena.lua";
        const auto source = Read(module);
        Check(s.Schema("Scripts/wave_arena.lua")->at("wave_size").maximum == 8, "typed wave size");
        f.Tick(150);
        Check(w.EntityCount() == 2 && s.GameText().empty(), "Edit does not tick");
        auto& fields = w.GetComponent<ScriptComponent>(1)->fields;
        fields["wave_size"] = 5.;
        auto saved = f.root / "Scenes/saved.json";
        Check(f.serializer.Save(w, saved.string()), "save edited field");
        f.Load(saved);
        Check(std::get<double>(w.GetComponent<ScriptComponent>(1)->fields.at("wave_size")) == 5., "round-trip field");
        for (int i = 0; i < 3; ++i)
        {
            s.BeginPlay(w);
            f.Tick(68);
            Check(w.EntityCount() == 7, "fresh Play spawns five targets");
            f.Load(saved);
        }
        f.Load(f.arena);
        s.BeginPlay(w);
        f.Tick(70);
        auto before = w.GetEntities();
        auto text = s.GameText();
        auto* target = w.GetComponent<TransformComponent>(3);
        const float x = target->x;
        f.Tick(1, true);
        Check(w.EntityCount() == 5 && target->x != x, "old pulse misses moving target");
        std::string wide = source;
        wide.replace(wide.find("1.65"), 4, "8.65");
        Write(module, wide);
        f.Reload();
        Check(w.GetEntities() == before && s.GameText() == text, "L2 keeps wave, HP and entity IDs");
        f.Tick(1, true);
        Check(w.EntityCount() == 4 && s.GameText().find("Hits 1") != std::string::npos, "new radius takes effect in Play");
        Write(module, "return { on_start = function() end }");
        f.Reload();
        Check(s.Status().find("missing on_update") != std::string::npos && w.EntityCount() == 4,
            "bad module contract preserves the active match");
        Write(module, "return !!");
        f.Reload();
        Check(s.Status().find("wave_arena.lua:1:") != std::string::npos, "syntax error includes module and line");
        f.Tick(1, true);
        Check(w.EntityCount() == 3, "failed reload retains working code and state");
        Write(module, source);
        f.Reload(false);
        Check(w.EntityCount() == 2 && s.GameText().empty(), "L1 removes old spawned entities");
        f.Tick(70);
        Check(w.EntityCount() == 5 && s.GameText().find("Hits 0") != std::string::npos, "L1 starts first wave");
        for (int i = 0; i < 20; ++i) f.Reload();
        f.Tick(1500, true);
        Check(s.GameText().starts_with("Victory") && s.GameText().find("Hits 9") != std::string::npos, "three-wave victory");
        f.Load(f.arena);
        s.BeginPlay(w);
        f.Tick(600);
        Check(s.GameText().starts_with("Defeat") && w.EntityCount() == 2, "defeat without input");

        f.Load(f.arena);
        auto& size = w.GetComponent<ScriptComponent>(1)->fields["wave_size"];
        size = true;
        f.Reload();
        Check(s.Status().find("invalid field 'wave_size'") != std::string::npos, "invalid field type reported");
        size = 20.;
        f.Reload();
        Check(s.Status().find("invalid field 'wave_size'") != std::string::npos, "out-of-range field rejected");
        const auto invalid = f.root / "Scenes/invalid.json";
        f.serializer.Save(w, invalid.string());
        SceneAsset invalidScene;
        std::string error;
        Check(f.serializer.Read(invalid.string(), invalidScene, error) && !s.ValidateScene(invalidScene),
            "scene schema checked before replacing the world");
        size = 3.;

        const auto prefab = f.root / "Prefabs/wave_target.json";
        const auto originalPrefab = Read(prefab);
        Write(prefab, R"({"entities":[{"transform":{"scaleX":"fast"}}]})");
        s.BeginPlay(w);
        f.Tick(72);
        Check(w.EntityCount() == 2, "broken prefab leaves no partial entity");
        Write(prefab, R"({"entities":[{"transform":{},"script":{"module":"Scripts/wave_target.lua","fields":{"speed":3.75}}}]})");
        f.Tick(65);
        Check(w.EntityCount() == 5 && std::get<double>(w.GetComponent<ScriptComponent>(3)->fields.at("speed")) == 3.75,
            "next spawn rereads repaired prefab");
        Write(prefab, originalPrefab);

        // Retain an old handle in module scope across a Play snapshot restore.
        f.Load(f.arena);
        const auto probe = f.root / "Scripts/probe.lua";
        Write(probe, R"(local previous
return {
  on_start = function(ctx, self)
    if previous then
      assert(not ctx.is_alive(previous) and ctx.get_position(previous) == nil and not ctx.destroy(previous))
      ctx.set_text("stale handle rejected")
    end
    previous = self.entity
  end,
  on_update = function(ctx, self)
    local pos = ctx.get_position(self.entity)
    ctx.spawn_prefab("Prefabs/wave_target.json", pos)
    ctx.destroy(self.entity)
    error("deliberate tick failure")
  end
})");
        f.Reload();
        auto setProbe = [&] { *w.GetComponent<ScriptComponent>(1) = ScriptComponent{"Scripts/probe.lua", {}}; };
        setProbe();
        s.BeginPlay(w);
        f.Tick(3);
        Check(w.EntityCount() == 2 && w.IsAlive(1), "failed callback discards spawn and destroy");
        auto entries = Logger::GetEntries();
        const auto errors = std::count_if(entries.begin(), entries.end(), [](const auto& e) {
            return e.message.find("deliberate tick failure") != std::string::npos
                && e.message.find("stack traceback") != std::string::npos;
        });
        Check(errors == 1, "one traceback for disabled instance");
        f.Load(f.arena);
        setProbe();
        s.BeginPlay(w);
        f.Tick(1);
        Check(s.GameText() == "stale handle rejected", "reused ID invalidates old handle");

        f.Load(f.arena);
        Write(module, "return !!");
        s.RequestReload(nullptr); // Invalid bytes prepared, waiting for the next frame.
        Write(module, source);
        f.Reload();
        Check(s.Status().starts_with("Loaded"), "most recent reload wins");
        s.RequestReload(&f.jobs);
        f.Load(assets / "Scenes/scene_test.json");
        s.ApplyPendingReload(w);
        Check(s.Status() == "Reload cancelled", "world replacement cancels pending publication");
        s.BeginPlay(w);
        f.Tick(5);
        Check(!w.ComponentCount<ScriptComponent>(), "legacy scene enters Play");
        s.RequestReload(&f.jobs);
    }
}

int main(int argc, char** argv)
{
    const bool autoOnly = argc == 3 && std::string_view(argv[2]) == "--auto-reload";
    if (argc != 2 && !autoOnly) { std::cerr << "Usage: ScriptingChecks <Assets directory> [--auto-reload]\n"; return 2; }
    Logger::Init();
    int code = 0;
    try
    {
        const auto assets = fs::absolute(argv[1]);
        {
            Fixture f(assets);
            CheckAutoReload(f);
        }
        if (!autoOnly)
        {
            Fixture f(assets);
            Run(f, assets);
        }
    }
    catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; code = 1; }
    Logger::Shutdown();
    return code;
}
