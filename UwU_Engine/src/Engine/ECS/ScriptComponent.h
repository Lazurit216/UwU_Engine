#pragma once

#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace UwU_Engine
{
    using ScriptValue = std::variant<double, bool, std::string>;
    using ScriptFields = std::map<std::string, ScriptValue>;

    struct ScriptComponent
    {
        std::string module;
        ScriptFields fields;
    };

    struct ScriptFieldSpec
    {
        ScriptValue initial;
        std::optional<double> minimum;
        std::optional<double> maximum;
        bool integer = false;
        std::vector<std::string> choices;
    };
    using ScriptSchema = std::map<std::string, ScriptFieldSpec>;
}
