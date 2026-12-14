#include "uwupch.h"
#include "ScriptModule.h"

namespace UwU_Engine::Scripting
{
    namespace
    {
        ScriptValue Scalar(const sol::object& value)
        {
            switch (value.get_type())
            {
            case sol::type::number: return value.as<double>();
            case sol::type::boolean: return value.as<bool>();
            case sol::type::string: return value.as<std::string>();
            default: throw std::runtime_error("expected number, boolean or string");
            }
        }

        void Set(sol::table& table, const std::string& key, const ScriptValue& value)
        {
            std::visit([&](const auto& v) { table[key] = v; }, value);
        }

        bool Accepts(const ScriptFieldSpec& spec, const ScriptValue& value)
        {
            if (value.index() != spec.initial.index()) return false;
            if (const auto* n = std::get_if<double>(&value))
                return std::isfinite(*n) && (!spec.integer || std::trunc(*n) == *n)
                    && (!spec.minimum || *n >= *spec.minimum) && (!spec.maximum || *n <= *spec.maximum);
            if (spec.choices.empty()) return true;
            const auto& str = std::get<std::string>(value);
            return std::find(spec.choices.begin(), spec.choices.end(), str) != spec.choices.end();
        }

        sol::table OptionalTable(sol::table module, const char* name)
        {
            sol::object value = module[name];
            if (!value.valid()) return sol::state_view(module.lua_state()).create_table();
            if (!value.is<sol::table>()) throw std::runtime_error(std::string(name) + " must be a table");
            return value.as<sol::table>();
        }

        ScriptFieldSpec Field(sol::table def)
        {
            ScriptFieldSpec spec{ Scalar(def["default"]) };
            const std::string type = def.get<std::string>("type");
            if (type == "number" || type == "integer")
            {
                if (!std::holds_alternative<double>(spec.initial)) throw std::runtime_error("expected numeric default");
                spec.integer = type == "integer";
                spec.minimum = def.get<sol::optional<double>>("min").value_or(-1e12);
                spec.maximum = def.get<sol::optional<double>>("max").value_or(1e12);
            }
            else if (type == "enum")
            {
                sol::table choices = def.get<sol::table>("choices");
                for (size_t i = 1; i <= choices.size(); ++i) spec.choices.push_back(choices.get<std::string>(i));
                if (spec.choices.empty() || !std::holds_alternative<std::string>(spec.initial))
                    throw std::runtime_error("invalid enum");
            }
            else if (!(type == "boolean" && std::holds_alternative<bool>(spec.initial))
                && !(type == "string" && std::holds_alternative<std::string>(spec.initial)))
                throw std::runtime_error("invalid field type or default: " + type);
            if (!Accepts(spec, spec.initial)) throw std::runtime_error("default outside field constraints");
            return spec;
        }
    }

    Runtime::Runtime()
    {
        lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
        lua.new_usertype<Handle>("EntityHandle", sol::no_constructor);
        context = lua.create_table();
    }

    void Runtime::Load(const std::string& path, const std::string& source)
    {
        sol::environment env(lua, sol::create);
        for (auto name : {"math", "string", "table", "pairs", "ipairs", "type", "assert", "error", "tostring", "tonumber"})
            env[name] = lua.get<sol::object>(name);
        auto result = lua.safe_script(source, env, sol::script_pass_on_error, "@" + path, sol::load_mode::text);
        if (!result.valid()) throw std::runtime_error(result.get<sol::error>().what());
        if (result.get_type() != sol::type::table) throw std::runtime_error(path + ": module must return a table");
        sol::table t = result.get<sol::table>();
        Module m;
        for (auto name : {"on_start", "on_update"})
            if (t.get<sol::object>(name).get_type() != sol::type::function) throw std::runtime_error(path + ": missing " + name);
        m.start = t["on_start"];
        m.update = t["on_update"];
        for (const auto& [key, value] : OptionalTable(t, "fields"))
            m.fields.emplace(key.as<std::string>(), Field(value.as<sol::table>()));
        for (const auto& [key, value] : OptionalTable(t, "state"))
        {
            const auto name = key.as<std::string>();
            if (value.is<sol::table>() && value.as<sol::table>().get<std::string>("type") == "entity")
                m.entityState.push_back(name);
            else m.defaults.emplace(name, Scalar(value));
        }
        modules.emplace(path, std::move(m));
    }

    void Runtime::Validate(const ScriptComponent& script) const
    {
        auto it = modules.find(script.module);
        if (it == modules.end()) throw std::runtime_error("missing module " + script.module);
        for (const auto& [name, value] : script.fields)
        {
            const auto field = it->second.fields.find(name);
            if (field == it->second.fields.end())
                throw std::runtime_error(script.module + ": unknown script.fields." + name);
            if (!Accepts(field->second, value))
                throw std::runtime_error(script.module + ": invalid field '" + name + "'");
        }
    }

    Instance Runtime::MakeInstance(const ScriptComponent& script, Handle handle)
    {
        Validate(script);
        auto& m = modules.at(script.module);
        sol::table self = lua.create_table(), fields = lua.create_table(), state = lua.create_table();
        for (const auto& [name, spec] : m.fields) Set(fields, name, spec.initial);
        for (const auto& [name, value] : script.fields) Set(fields, name, value);
        for (const auto& [name, value] : m.defaults) Set(state, name, value);
        self["entity"] = handle;
        self["fields"] = fields;
        self["state"] = state;
        return {script.module, std::move(self)};
    }

    void Runtime::Migrate(Instance& to, const Instance& from, const Module& oldModule)
    {
        const auto& m = modules.at(to.module);
        sol::table prev = from.self["state"], dest = to.self["state"];
        for (const auto& [name, initial] : m.defaults)
        {
            auto old = oldModule.defaults.find(name);
            if (old == oldModule.defaults.end() || old->second.index() != initial.index()) continue;
            sol::object v = prev[name];
            if (!v.valid()) continue;
            ScriptValue value = Scalar(v);
            if (value.index() == initial.index()) Set(dest, name, value);
        }
        for (const auto& name : m.entityState)
        {
            if (std::find(oldModule.entityState.begin(), oldModule.entityState.end(), name) == oldModule.entityState.end()) continue;
            sol::object v = prev[name];
            if (v.is<Handle>()) dest[name] = v.as<Handle>();
        }
        to.started = from.started;
        to.disabled = from.disabled;
    }
}
