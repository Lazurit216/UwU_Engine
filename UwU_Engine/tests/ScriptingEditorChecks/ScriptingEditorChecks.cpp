#include "uwupch.h"
#include "Engine/GameState/States/EditorState.h"
#include "Engine/Resources/ResourceManager.h"
#include "imgui_internal.h"
#include "ImGuizmo.h"
#include <condition_variable>
#include <map>
extern "C"
{
#include "lua.h"
}

using namespace UwU_Engine;
namespace fs = std::filesystem;
std::mutex stateMutex;
std::unordered_set<lua_State*> states;
int opened = 0, closed = 0;
const auto mainThread = std::this_thread::get_id();
std::condition_variable gate;
bool holdWorker = false, workerWaiting = false, workerTimedOut = false;
extern "C" void observed_open(lua_State* state)
{
    std::unique_lock lock(stateMutex);
    states.insert(state);
    ++opened;
    if (holdWorker && std::this_thread::get_id() != mainThread)
    {
        workerWaiting = true;
        gate.notify_all();
        workerTimedOut = !gate.wait_for(lock, std::chrono::seconds(8), [] { return !holdWorker; });
    }
}
extern "C" void observed_close(lua_State* state)
{
    std::scoped_lock lock(stateMutex);
    if (states.erase(state) != 1)
        std::abort();
    ++closed;
}

void require(bool ok, const std::string& label)
{
    if (!ok)
        throw std::runtime_error(label);
}

// Each live instance owns its 'self' table by a sol registry reference.
int instanceCount()
{
    std::scoped_lock lock(stateMutex);
    require(states.size() == 1, "expected exactly one live VM");
    auto* L = *states.begin();
    int count = 0;
    lua_pushnil(L);
    while (lua_next(L, LUA_REGISTRYINDEX))
    {
        if (lua_istable(L, -1))
        {
            lua_pushliteral(L, "entity");
            lua_rawget(L, -2);
            if (lua_isuserdata(L, -1))
                ++count;
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    return count;
}

std::map<std::string, ImRect> items;
bool captureSlider = false;
std::string sliderText;
void ImGuiTestEngineHook_ItemInfo(ImGuiContext* g, ImGuiID id, const char* label, ImGuiItemStatusFlags)
{
    if (!label || !*label)
        return;
    if (g->LastItemData.ID == id)
        items[label] = g->LastItemData.NavRect;
    if (captureSlider && std::string_view(label) == "show_hint")
        ImGui::LogToBuffer();
    if (captureSlider && std::string_view(label) == "wave_size")
    {
        sliderText = g->LogBuffer.c_str();
        ImGui::LogFinish();
        captureSlider = false;
    }
}
void ImGuiTestEngineHook_ItemAdd(ImGuiContext*, ImGuiID, const ImRect&, const ImGuiLastItemData*)
{
}
void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...)
{
}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID)
{
    return nullptr;
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cerr << "Usage: ScriptingEditorChecks <Assets directory>\n";
        return 2;
    }
    const fs::path assets = fs::absolute(argv[1]);
    const fs::path scratch =
        fs::temp_directory_path() / std::format("uwu-editor-check-{}-{}", GetCurrentProcessId(), GetTickCount64());
    const fs::path testAssets = scratch / "Assets";
    const fs::path arena = testAssets / "Scenes/script_wave_arena.json";
    if (!fs::create_directory(scratch))
        return 1;
    struct Cleanup
    {
        fs::path directory;
        ~Cleanup()
        {
            std::error_code ignored;
            fs::remove_all(directory, ignored);
        }
    } cleanup{scratch};
    try
    {
        fs::create_directories(arena.parent_path());
        fs::copy_file(assets / "Scenes/script_wave_arena.json", arena);
        for (const auto* folder : {"Scripts", "Prefabs"})
            fs::copy(assets / folder, testAssets / folder, fs::copy_options::recursive);
    }
    catch (const fs::filesystem_error& error)
    {
        std::cerr << "FAIL preparing arena: " << error.what() << '\n';
        return 1;
    }
    Logger::Init();
    JobSystem jobs;
    jobs.Initialize();
    auto& resources = ResourceManager::Instance();
    resources.StartAsyncLoads(jobs);
    auto path = arena.string();
    auto game = std::make_shared<GameplayState>(nullptr, L"Assets/Shaders/Color.hlsl", path);
    EditorState editor(game, path);
    StateContext ctx{};
    ctx.jobs = &jobs;
    auto* gui = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280, 720};
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    gui->TestEngineHookItems = true;
    editor.OnEnter(ctx);
    int code = 0;
    try
    {
        auto frame = [&] {
            resources.PumpAsyncLoads();
            jobs.CollectCompleted();
            editor.Update(ctx, 1.f / 60);
            ImGui::NewFrame();
            ImGuizmo::BeginFrame();
            items.clear();
            editor.Render(ctx);
            ImGui::Render();
        };
        auto settle = [&] {
            resources.WaitForAsyncLoads();
            for (int i = 0; i < 5; ++i)
                frame();
        };
        auto click = [&](const char* label, float fraction = .5f) {
            require(items.contains(label), std::string("missing UI item: ") + label);
            const auto rect = items.at(label);
            const float x = rect.Min.x + fraction * rect.GetWidth(), y = rect.GetCenter().y;
            std::cout << "Mouse: " << label << " (" << x << ", " << y << ")\n";
            io.AddMousePosEvent(x, y);
            frame();
            io.AddMouseButtonEvent(0, true);
            frame();
            io.AddMouseButtonEvent(0, false);
            frame();
            frame();
        };
        World& world = game->GetWorld();
        auto size = [&] {
            const auto* script = world.GetComponent<ScriptComponent>(1);
            require(script != nullptr, "beacon script missing");
            const auto field = script->fields.find("wave_size");
            const auto& value = field != script->fields.end() ? field->second :
                game->Scripts().Schema(script->module)->at("wave_size").initial;
            return std::get<double>(value);
        };
        settle();
        click("Main camera##entity_2");
        require(!items.contains("wave_size"), "camera selected");
        click("Beacon##entity_1");
        require(size() == 3, "initial size");
        click("wave_size", .57f);
        require(size() == 5, "slider: five");
        click("File");
        click("Save Scene");
        click("wave_size", .01f);
        require(size() == 1, "unsaved slider change");
        click("File");
        click("Load Scene");
        click("Scenes\\script_wave_arena.json");
        settle();
        require(items.contains("wave_size") && size() == 5, "reopened: five");
        captureSlider = true;
        frame();
        std::cout << "Rendered slider:" << sliderText << "\n";
        std::erase(sliderText, ' ');
        require(sliderText.find("{5}wave_size") != std::string::npos, "rendered slider value");
        std::cout << "PASS mouse save, overwrite in memory, reload: wave_size=5\n";
        click("wave_size", .99f);
        require(size() == 8, "reopened slider maximum");
        click("wave_size", .57f);
        require(size() == 5, "restore five");
        for (int cycle = 0; cycle < 3; ++cycle)
        {
            click("Play");
            for (int i = 0; i < 68; ++i)
                frame();
            int targets = 0;
            world.ForEach<TagComponent>([&](EntityId, const TagComponent& tag) {
                if (tag.name == "Wave target")
                    ++targets;
            });
            require(targets == 5, "five Wave target entities");
            require(world.EntityCount() == 7 && instanceCount() == 6, "five targets and six instances");
            if (cycle == 0)
            {
                for (int i = 0; i < 20; ++i)
                {
                    game->Scripts().RequestReload(&jobs);
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                    while (game->Scripts().Status().starts_with("Preparing") &&
                           std::chrono::steady_clock::now() < deadline)
                    {
                        game->Scripts().ApplyPendingReload(world);
                        std::this_thread::yield();
                    }
                    require(game->Scripts().Status().starts_with("Loaded") && instanceCount() == 6,
                            "reload left extra VM or instance");
                }
                std::cout << "PASS 20 reloads: one VM, six live instances at every publication\n";
            }
            click("Edit");
            settle();
            require(world.EntityCount() == 2 && instanceCount() == 0, "Stop must release all instances");
        }
        std::cout << "PASS three mouse Play/Stop cycles: five targets, six instances in Play, zero in Edit\n";
        {
            std::scoped_lock lock(stateMutex);
            holdWorker = true;
        }
        game->Scripts().RequestReload(&jobs);
        std::unique_lock lock(stateMutex);
        require(gate.wait_for(lock, std::chrono::seconds(2), [] { return workerWaiting; }),
                "worker entered Prepare");
    }
    catch (const std::exception& e)
    {
        std::cerr << "FAIL " << e.what() << "\n";
        code = 1;
    }
    editor.OnExit(ctx);
    resources.StopAsyncLoads(jobs);
    {
        std::scoped_lock lock(stateMutex);
        if (code == 0 && (workerTimedOut || states.size() != 1))
        {
            std::cerr << "FAIL expected only the worker VM after closing the editor\n";
            code = 1;
        }
    }
    std::thread release([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::scoped_lock lock(stateMutex);
        holdWorker = false;
        gate.notify_all();
    });
    jobs.Shutdown();
    {
        std::scoped_lock lock(stateMutex);
        if (workerWaiting && (workerTimedOut || holdWorker || !states.empty()))
        {
            std::cerr << "FAIL shutdown did not drain the pending reload\n";
            code = 1;
        }
    }
    release.join();
    if (!code)
        std::cout << "PASS shutdown waited for background Prepare after the active VM closed\n";
    std::cout << "Lua states opened=" << opened << " closed=" << closed << " live=" << states.size() << "\n";
    if (!states.empty() || opened != closed)
        code = 1;
    resources.Clear();
    ImGui::DestroyContext();
    Logger::Shutdown();
    return code;
}
