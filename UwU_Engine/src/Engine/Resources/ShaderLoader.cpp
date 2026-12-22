#include "uwupch.h"
#include "ShaderLoader.h"

namespace UwU_Engine
{
    bool ShaderLoader::Load(const std::string& path, ShaderAsset& out, std::string& error)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            error = "cannot open shader file";
            return false;
        }

        // The renderer compiles cached source strings. Inline local headers here so
        // their contents participate in the pipeline key and the hot-reload watch.
        std::ostringstream stream;
        std::string line;
        while (std::getline(file, line))
        {
            std::string_view text(line);
            text.remove_prefix((std::min)(text.find_first_not_of(" \t"), text.size()));
            constexpr std::string_view prefix = "#include \"";
            if (!text.starts_with(prefix) || text.find('"', prefix.size()) == text.npos)
            {
                stream << line << '\n';
                continue;
            }
            text.remove_prefix(prefix.size());
            const auto header = (std::filesystem::path(path).parent_path() / text.substr(0, text.find('"'))).lexically_normal();
            std::error_code ec;
            out.dependencies[header.string()] = std::filesystem::last_write_time(header, ec);
            std::ifstream include(header, std::ios::binary);
            if (!include)
            {
                error = "cannot open shader include " + header.string();
                return false;
            }
            stream << include.rdbuf() << '\n';
        }

        out.sourceCode = stream.str();

        if (out.sourceCode.empty())
        {
            error = "shader file is empty";
            return false;
        }

        UWU_ENGINE_INFO("[ShaderLoader] Loaded '{}' ({} bytes)",
            path, out.sourceCode.size());
        return true;
    }
}
