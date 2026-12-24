#include "uwupch.h"
#include "ImGuiThemes.h"

#include <sol/sol.hpp>
#include <string_view>

namespace UwU_Engine
{
    namespace
    {
        constexpr std::pair<std::string_view, ImVec2 ImGuiStyle::*> kVectorFields[] = {
            {"WindowPadding", &ImGuiStyle::WindowPadding},
            {"FramePadding", &ImGuiStyle::FramePadding},
            {"CellPadding", &ImGuiStyle::CellPadding},
            {"ItemSpacing", &ImGuiStyle::ItemSpacing},
            {"ItemInnerSpacing", &ImGuiStyle::ItemInnerSpacing},
        };

        constexpr std::pair<std::string_view, float ImGuiStyle::*> kScalarFields[] = {
            {"ScrollbarSize", &ImGuiStyle::ScrollbarSize},
            {"GrabMinSize", &ImGuiStyle::GrabMinSize},
            {"WindowBorderSize", &ImGuiStyle::WindowBorderSize},
            {"ChildBorderSize", &ImGuiStyle::ChildBorderSize},
            {"PopupBorderSize", &ImGuiStyle::PopupBorderSize},
            {"FrameBorderSize", &ImGuiStyle::FrameBorderSize},
            {"WindowRounding", &ImGuiStyle::WindowRounding},
            {"ChildRounding", &ImGuiStyle::ChildRounding},
            {"FrameRounding", &ImGuiStyle::FrameRounding},
            {"PopupRounding", &ImGuiStyle::PopupRounding},
            {"ScrollbarRounding", &ImGuiStyle::ScrollbarRounding},
            {"GrabRounding", &ImGuiStyle::GrabRounding},
            {"TabRounding", &ImGuiStyle::TabRounding},
        };

        float ReadNumber(const sol::object& value, const std::string& field,
            double maximum = std::numeric_limits<float>::max())
        {
            if (value.get_type() == sol::type::number)
            {
                const double number = value.as<double>();
                if (std::isfinite(number) && number >= 0.0 && number <= maximum)
                    return static_cast<float>(number);
            }
            throw std::runtime_error("invalid number in " + field);
        }

        sol::table ReadTable(const sol::object& value, const std::string& field)
        {
            if (value.get_type() != sol::type::table)
                throw std::runtime_error(field + " must be a table");
            return value.as<sol::table>();
        }

        void ReadLayout(const sol::table& layout, ImGuiStyle& style)
        {
            const auto fieldName = [](const auto& field) { return field.first; };
            for (const auto& [key, value] : layout)
            {
                if (key.get_type() != sol::type::string)
                    throw std::runtime_error("style field names must be strings");
                const auto name = key.as<std::string>();
                const auto scalar = std::ranges::find(kScalarFields, std::string_view(name), fieldName);
                if (scalar != std::end(kScalarFields))
                {
                    style.*(scalar->second) = ReadNumber(value, name);
                    continue;
                }
                const auto vector = std::ranges::find(kVectorFields, std::string_view(name), fieldName);
                if (vector == std::end(kVectorFields))
                    throw std::runtime_error("unknown style field " + name);
                const auto pair = ReadTable(value, name);
                style.*(vector->second) = ImVec2(
                    ReadNumber(pair.raw_get<sol::object>(1), name),
                    ReadNumber(pair.raw_get<sol::object>(2), name));
            }
        }

        void ReadPalette(const sol::table& colors, ImGuiStyle& style)
        {
            for (const auto& [key, value] : colors)
            {
                if (key.get_type() != sol::type::string)
                    throw std::runtime_error("color names must be strings");
                const auto name = key.as<std::string>();
                ImGuiCol color = 0;
                for (; color < ImGuiCol_COUNT; ++color)
                    if (name == ImGui::GetStyleColorName(color))
                        break;
                if (color == ImGuiCol_COUNT)
                    throw std::runtime_error("unknown color " + name);

                const auto rgba = ReadTable(value, name);
                style.Colors[color] = ImVec4(
                    ReadNumber(rgba.raw_get<sol::object>(1), name, 1.0),
                    ReadNumber(rgba.raw_get<sol::object>(2), name, 1.0),
                    ReadNumber(rgba.raw_get<sol::object>(3), name, 1.0),
                    ReadNumber(rgba.raw_get<sol::object>(4), name, 1.0));
            }
        }

        ImGuiStyle LoadTheme(const std::filesystem::path& path, const std::string& name)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
                throw std::runtime_error("cannot open file");
            std::ostringstream source;
            source << file.rdbuf();

            sol::state lua;
            auto result = lua.safe_script(source.str(), sol::script_pass_on_error, "@" + name, sol::load_mode::text);
            if (!result.valid())
                throw std::runtime_error(result.get<sol::error>().what());
            if (result.get_type() != sol::type::table)
                throw std::runtime_error("theme must return a table");

            ImGuiStyle style;
            ImGui::StyleColorsDark(&style);
            const auto theme = result.get<sol::table>();
            const auto layout = theme.raw_get<sol::object>("style");
            if (layout.valid())
                ReadLayout(ReadTable(layout, "style"), style);
            const auto colors = theme.raw_get<sol::object>("colors");
            if (colors.valid())
                ReadPalette(ReadTable(colors, "colors"), style);
            return style;
        }
    }

    void ImGuiThemes::Load(const std::filesystem::path& directory)
    {
        m_themes = {{"Dark", {}}, {"Light", {}}, {"Classic", {}}};
        ImGui::StyleColorsDark(&m_themes[0].style);
        ImGui::StyleColorsLight(&m_themes[1].style);
        ImGui::StyleColorsClassic(&m_themes[2].style);

        std::vector<std::filesystem::path> paths;
        std::error_code error;
        for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        {
            std::error_code fileError;
            if (it->path().extension() == ".lua" && it->is_regular_file(fileError))
                paths.push_back(it->path());
        }
        if (error && error != std::errc::no_such_file_or_directory)
            UWU_ENGINE_WARN("[ImGui] Theme scan failed: {}", error.message());
        std::ranges::sort(paths);

        m_current = 0;
        for (const auto& path : paths)
        {
            const auto stem = path.stem().u8string();
            const std::string name(stem.begin(), stem.end());
            try
            {
                m_themes.push_back({name, LoadTheme(path, name)});
                if (name == "Amethyst")
                    m_current = m_themes.size() - 1;
            }
            catch (const std::exception& e)
            {
                UWU_ENGINE_WARN("[ImGui] Theme '{}': {}", name, e.what());
            }
        }
        m_requested = m_current;
        ImGui::GetStyle() = m_themes[m_current].style;
    }

    void ImGuiThemes::DrawMenu()
    {
        if (!ImGui::BeginMenu("Theme"))
            return;

        for (size_t i = 0; i < m_themes.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::MenuItem(m_themes[i].name.c_str(), nullptr, i == m_current))
                m_requested = i;
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }

    void ImGuiThemes::ApplyPending()
    {
        if (m_requested == m_current)
            return;

        m_current = m_requested;
        ImGui::GetStyle() = m_themes[m_current].style;
    }
}
