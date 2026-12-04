#pragma once

#include "Engine/ECS/ScriptComponent.h"
#include "Engine/ECS/Entity.h"
#include <sol/sol.hpp>

namespace UwU_Engine::Scripting
{
    struct Handle
    {
        EntityId id;
        uint64_t generation;
    };

    struct Module
    {
        sol::protected_function start, update;
        ScriptSchema fields;
        ScriptFields defaults;
        std::vector<std::string> entityState;
    };

    struct Instance
    {
        std::string module;
        sol::table self;
        bool started = false;
        bool disabled = false;
    };

    struct Runtime
    {
        sol::state lua; // Destroy all Lua references before their owning VM.
        sol::table context;
        std::map<std::string, Module> modules;
        std::map<EntityId, Instance> instances;
        Runtime();
        void Load(const std::string& path, const std::string& source);
        Instance MakeInstance(const ScriptComponent& script, Handle handle);
        void Validate(const ScriptComponent& script) const;
        void Migrate(Instance& to, const Instance& from, const Module& oldModule);
    };
}
