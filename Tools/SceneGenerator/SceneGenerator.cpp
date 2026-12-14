#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    using Json = nlohmann::ordered_json;
    namespace fs = std::filesystem;

    struct TileLayout
    {
        int columns;
        int rows;
    };

    struct SceneTemplate
    {
        int version;
        Json camera;
        std::array<Json, 4> cubes;
    };

    SceneTemplate ReadTemplate(const fs::path& path)
    {
        std::ifstream file(path);
        if (!file)
            throw std::runtime_error("Cannot open template: " + path.string());

        const Json scene = Json::parse(file);
        SceneTemplate result{ scene.at("version").get<int>(), {}, {} };
        std::size_t cubeCount = 0;
        for (const auto& entity : scene.at("entities"))
        {
            if (entity.contains("camera"))
                result.camera = entity;
            if (!entity.contains("meshRenderer"))
                continue;
            if (cubeCount == result.cubes.size() || !entity.contains("script"))
                throw std::runtime_error("Expected four cube templates with a rotation script");
            result.cubes[cubeCount++] = entity;
        }

        if (result.camera.is_null() || cubeCount != result.cubes.size())
            throw std::runtime_error("Expected one camera and four cubes");
        return result;
    }

    double RoundPosition(double value)
    {
        return std::round(value * 100.0) / 100.0;
    }

    void GeneratePair(const fs::path& destination, const SceneTemplate& scene, TileLayout layout)
    {
        const int tiles = layout.columns * layout.rows;
        const int cubes = tiles * static_cast<int>(scene.cubes.size());
        const auto& upperLeft = scene.cubes[0].at("transform");
        const auto& upperRight = scene.cubes[1].at("transform");
        const auto& lowerLeft = scene.cubes[2].at("transform");
        const double stepX = upperRight.at("x").get<double>() - upperLeft.at("x").get<double>();
        const double stepY = upperLeft.at("y").get<double>() - lowerLeft.at("y").get<double>();
        const double tileCenterX = upperLeft.at("x").get<double>() + stepX / 2.0;
        const double tileCenterY = upperLeft.at("y").get<double>() - stepY / 2.0;

        double radius = 0.0;
        double halfDepth = 0.0;
        for (const auto& cube : scene.cubes)
        {
            const auto& transform = cube.at("transform");
            radius = std::max(radius, std::hypot(
                transform.at("scaleX").get<double>(), transform.at("scaleY").get<double>()) / 2.0);
            halfDepth = std::max(halfDepth, transform.at("scaleZ").get<double>() / 2.0);
        }
        if (stepX <= 2.0 * radius || stepY <= 2.0 * radius)
            throw std::runtime_error("The template spacing must leave room for rotation");

        Json camera = scene.camera;
        const double halfWidth = (2 * layout.columns - 1) * stepX / 2.0 + radius;
        const double halfHeight = (2 * layout.rows - 1) * stepY / 2.0 + radius;
        const double tanHalfFov = std::tan(camera["camera"].at("fovYRadians").get<double>() / 2.0);
        // Frame both grids within the central editor viewport at 16:9.
        const double distance = std::max(halfWidth / (tanHalfFov * (16.0 / 9.0) * 0.54),
            halfHeight / (tanHalfFov * 0.45)) + halfDepth;
        camera["transform"]["x"] = 0.0;
        camera["transform"]["y"] = RoundPosition(-0.20 * distance * tanHalfFov);
        camera["transform"]["z"] = RoundPosition(-distance);
        camera["camera"]["farPlane"] = std::max(camera["camera"].at("farPlane").get<double>(), 2.0 * distance);

        const std::string stem = "test_cubes_" + std::to_string(cubes);
        const auto staticPath = destination / (stem + "_static.json");
        const auto spinPath = destination / (stem + "_spin_z.json");
        const std::string suffix = "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
        const fs::path staticTemp = staticPath.string() + suffix;
        const fs::path spinTemp = spinPath.string() + suffix;

        try
        {
            std::ofstream still(staticTemp, std::ios::binary);
            std::ofstream spinning(spinTemp, std::ios::binary);
            still.exceptions(std::ios::failbit | std::ios::badbit);
            spinning.exceptions(std::ios::failbit | std::ios::badbit);

            for (auto* file : { &still, &spinning })
                *file << "{\n  \"version\": " << scene.version << ",\n  \"entities\": [\n    " << camera.dump();

            for (int tile = 0; tile < tiles; ++tile)
            {
                const int column = tile % layout.columns;
                const int row = tile / layout.columns;
                const double offsetX = (column - (layout.columns - 1) / 2.0) * 2.0 * stepX;
                const double offsetY = ((layout.rows - 1) / 2.0 - row) * 2.0 * stepY;

                for (std::size_t i = 0; i < scene.cubes.size(); ++i)
                {
                    const auto number = tile * scene.cubes.size() + i + 1;
                    Json cube = scene.cubes[i];
                    cube["id"] = number + 1;
                    cube["tag"]["name"] = "Cube " + std::to_string(number);
                    auto& transform = cube["transform"];
                    transform["x"] = RoundPosition(transform.at("x").get<double>() - tileCenterX + offsetX);
                    transform["y"] = RoundPosition(transform.at("y").get<double>() - tileCenterY + offsetY);

                    spinning << ",\n    " << cube.dump();
                    cube.erase("script");
                    still << ",\n    " << cube.dump();
                }
            }

            for (auto* file : { &still, &spinning })
            {
                *file << "\n  ]\n}\n";
                file->close();
            }
            fs::rename(staticTemp, staticPath);
            fs::rename(spinTemp, spinPath);
        }
        catch (...)
        {
            std::error_code ignored;
            fs::remove(staticTemp, ignored);
            fs::remove(spinTemp, ignored);
            throw;
        }

        std::cout << "Generated " << tiles << " tiles (" << cubes << " cubes per scene)\n"
                  << "  " << staticPath.string() << '\n'
                  << "  " << spinPath.string() << '\n';
    }
}

int main(int argc, char* argv[])
{
    const std::string_view count = argc == 3 ? argv[2] : "";
    if ((argc != 2 && argc != 3) || (argc == 3 && count != "4000" && count != "10000"))
    {
        std::cerr << "Usage: SceneGenerator <scene-directory> [4000|10000]\n";
        return 1;
    }

    try
    {
        const fs::path scenes = argv[1];
        const auto scene = ReadTemplate(scenes / "test_cubes_spin_z.json");
        const auto output = scenes / "Generated";
        fs::create_directories(output);
        if (count.empty() || count == "4000")
            GeneratePair(output, scene, { 40, 25 });
        if (count.empty() || count == "10000")
            GeneratePair(output, scene, { 50, 50 });
    }
    catch (const std::exception& error)
    {
        std::cerr << "Scene generation failed: " << error.what() << '\n';
        return 1;
    }
}
