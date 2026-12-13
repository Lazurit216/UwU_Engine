#include "uwupch.h"
#include "MaterialLoader.h"

#include <nlohmann/json.hpp>

namespace UwU_Engine
{
    namespace
    {
        using Json = nlohmann::json;
        namespace fs = std::filesystem;

        fs::path Resolve(const fs::path& owner, const fs::path& reference)
        {
            if (reference.empty() || reference.is_absolute()) return reference;
            const auto local = (owner.parent_path() / reference).lexically_normal();
            return !fs::exists(local) && fs::exists(reference) ? reference : local;
        }

        void ReadLayer(const fs::path& path, MaterialAsset& asset)
        {
            const auto key = fs::weakly_canonical(path).string();
            std::error_code ec;
            if (!asset.dependencies.emplace(key, fs::last_write_time(key, ec)).second)
                throw std::runtime_error("material inheritance cycle at " + key);
            try
            {
                std::ifstream input(path);
                if (!input) throw std::runtime_error("cannot open material");
                const Json doc = Json::parse(input);
                if (!doc.is_object()) throw std::runtime_error("expected JSON object");
                if (doc.contains("parent"))
                    ReadLayer(Resolve(path, doc.at("parent").get<std::string>()), asset);
                auto& m = asset.material;
                if (doc.contains("color"))
                {
                    const auto color = doc.at("color").get<std::vector<float>>();
                    if (color.size() != 4) throw std::runtime_error("color requires four numbers");
                    m.baseColor = {color[0], color[1], color[2], color[3]};
                    asset.hasBaseColor = true;
                }
                if (doc.contains("shaderPath"))
                {
                    m.shaderPath = Resolve(path, doc.at("shaderPath").get<std::string>()).wstring();
                    if (m.shaderPath.empty()) throw std::runtime_error("empty shaderPath");
                    asset.hasShaderPath = true;
                }
                if (doc.contains("texturePath"))
                {
                    m.texturePath = Resolve(path, doc.at("texturePath").get<std::string>()).string();
                    asset.hasTexturePath = true;
                }
                if (doc.contains("parameters"))
                {
                    const auto& params = doc.at("parameters");
                    if (!params.is_object()) throw std::runtime_error("parameters must be an object");
                    for (const auto& [name, value] : params.items())
                    {
                        auto v = value.is_number() ? std::vector<float>{value.get<float>()}
                                                   : value.get<std::vector<float>>();
                        if (v.empty() || v.size() > 4 || name == "baseColor")
                            throw std::runtime_error("invalid parameter " + name);
                        m.parameters[name] = std::move(v);
                    }
                }
                m.alphaBlend = doc.value("alphaBlend", m.alphaBlend);
                m.depthTest = doc.value("depthTest", m.depthTest);
                m.depthWrite = doc.value("depthWrite", m.depthWrite);
                m.vertexEntry = doc.value("vertexEntry", m.vertexEntry);
                m.pixelEntry = doc.value("pixelEntry", m.pixelEntry);
                m.vertexProfile = doc.value("vertexProfile", m.vertexProfile);
                m.pixelProfile = doc.value("pixelProfile", m.pixelProfile);
            }
            catch (const std::exception& e) { throw std::runtime_error(key + ": " + e.what()); }
        }
    }

    bool MaterialLoader::Load(const std::string& path, MaterialAsset& out, std::string& error)
    {
        try { ReadLayer(path, out); return true; }
        catch (const std::exception& e) { error = e.what(); return false; }
    }
}
