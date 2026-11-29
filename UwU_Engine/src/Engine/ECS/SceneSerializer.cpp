#include "uwupch.h"
#include "SceneSerializer.h"

#include "Engine/ECS/Components.h"
#include "Engine/Renderer/MeshGeometry.h"
#include "Engine/Profiling.h"

#include <nlohmann/json.hpp>

namespace UwU_Engine
{
    struct SceneDocument
    {
        nlohmann::json entities;
    };

    namespace
    {
        using Json = nlohmann::json;

        std::string NarrowPath(const std::wstring& value)
        {
            std::string result;
            result.reserve(value.size());
            for (wchar_t ch : value)
                result.push_back(ch >= 0 && ch <= 127 ? static_cast<char>(ch) : '?');
            return result;
        }

        std::wstring WidenPath(const std::string& value)
        {
            std::wstring result;
            result.reserve(value.size());
            for (char ch : value)
                result.push_back(static_cast<unsigned char>(ch));
            return result;
        }

        const char* PrimitiveToString(PrimitiveType primitive)
        {
            switch (primitive)
            {
            case PrimitiveType::Line:       return "Line";
            case PrimitiveType::Triangle:   return "Triangle";
            case PrimitiveType::Quad:       return "Quad";
            case PrimitiveType::Cube:       return "Cube";
            case PrimitiveType::Box:        return "Box";
            case PrimitiveType::Sphere:     return "Sphere";
            case PrimitiveType::Plane:      return "Plane";
            case PrimitiveType::CustomMesh: return "CustomMesh";
            default:                        return "Triangle";
            }
        }

        PrimitiveType PrimitiveFromString(const std::string& value)
        {
            if (value == "Line") return PrimitiveType::Line;
            if (value == "Quad") return PrimitiveType::Quad;
            if (value == "Cube") return PrimitiveType::Cube;
            if (value == "Box") return PrimitiveType::Box;
            if (value == "Sphere") return PrimitiveType::Sphere;
            if (value == "Plane") return PrimitiveType::Plane;
            if (value == "CustomMesh") return PrimitiveType::CustomMesh;
            return PrimitiveType::Triangle;
        }

        const char* ColliderTypeToString(ColliderType type)
        {
            switch (type)
            {
            case ColliderType::Sphere: return "Sphere";
            case ColliderType::Box:
            default:                   return "Box";
            }
        }

        ColliderType ColliderTypeFromString(const std::string& value)
        {
            if (value == "Sphere") return ColliderType::Sphere;
            return ColliderType::Box;
        }

        const Json* FindMember(const Json& object, const char* key)
        {
            if (!object.is_object())
                return nullptr;

            const auto it = object.find(key);
            return it == object.end() ? nullptr : &(*it);
        }

        float ReadFloat(const Json& object, const char* key, float fallback)
        {
            const Json* value = FindMember(object, key);
            return value && value->is_number() ? value->get<float>() : fallback;
        }

        EntityId ReadEntityId(const Json& object, const char* key, EntityId fallback)
        {
            const Json* value = FindMember(object, key);
            if (!value)
                return fallback;
            if (!value->is_number())
                return kInvalidEntity;
            const double id = value->get<double>();
            if (id < 1 || id > std::numeric_limits<EntityId>::max() || std::trunc(id) != id)
                return kInvalidEntity;
            return static_cast<EntityId>(id);
        }

        bool ReadBool(const Json& object, const char* key, bool fallback)
        {
            const Json* value = FindMember(object, key);
            return value && value->is_boolean() ? value->get<bool>() : fallback;
        }

        std::string ReadString(const Json& object, const char* key, const std::string& fallback = "")
        {
            const Json* value = FindMember(object, key);
            return value && value->is_string() ? value->get<std::string>() : fallback;
        }

        float ReadArrayFloat(const Json& array, size_t index, float fallback)
        {
            if (!array.is_array() || index >= array.size() || !array[index].is_number())
                return fallback;

            return array[index].get<float>();
        }

        Color4 ReadColor(const Json& value, Color4 fallback = {})
        {
            if (!value.is_array() || value.size() < 4)
                return fallback;

            return Color4{
                ReadArrayFloat(value, 0, fallback.r),
                ReadArrayFloat(value, 1, fallback.g),
                ReadArrayFloat(value, 2, fallback.b),
                ReadArrayFloat(value, 3, fallback.a)
            };
        }

        Json WriteVector3(const Vector3& value)
        {
            return Json::array({ value.x, value.y, value.z });
        }

        Vector3 ReadVector3(const Json& value, Vector3 fallback = {})
        {
            if (!value.is_array() || value.size() < 3)
                return fallback;

            return Vector3{
                ReadArrayFloat(value, 0, fallback.x),
                ReadArrayFloat(value, 1, fallback.y),
                ReadArrayFloat(value, 2, fallback.z)
            };
        }

        Json WriteTransform(const TransformComponent& transform)
        {
            return Json{
                { "x", transform.x },
                { "y", transform.y },
                { "z", transform.z },
                { "rotationX", transform.rotationX },
                { "rotationY", transform.rotationY },
                { "rotationZ", transform.rotationZ },
                { "scaleX", transform.scaleX },
                { "scaleY", transform.scaleY },
                { "scaleZ", transform.scaleZ }
            };
        }

        TransformComponent ReadTransform(const Json& value)
        {
            TransformComponent transform;
            transform.x = ReadFloat(value, "x", 0.0f);
            transform.y = ReadFloat(value, "y", 0.0f);
            transform.z = ReadFloat(value, "z", 0.0f);
            transform.rotationX = ReadFloat(value, "rotationX", 0.0f);
            transform.rotationY = ReadFloat(value, "rotationY", 0.0f);
            transform.rotationZ = ReadFloat(value, "rotationZ", 0.0f);
            transform.scaleX = ReadFloat(value, "scaleX", 1.0f);
            transform.scaleY = ReadFloat(value, "scaleY", 1.0f);
            transform.scaleZ = ReadFloat(value, "scaleZ", 1.0f);
            return transform;
        }

        std::string ResolveSceneAssetPath(const std::string& scenePath, const std::string& assetPath)
        {
            if (assetPath.empty())
                return {};

            std::filesystem::path path(assetPath);
            if (path.is_absolute() || std::filesystem::exists(path))
                return path.string();

            std::filesystem::path sceneFile(scenePath);
            sceneFile = sceneFile.lexically_normal();

            std::filesystem::path sourcePrefix;
            for (const auto& part : sceneFile)
            {
                if (part == "Assets")
                    break;

                sourcePrefix /= part;
            }

            if (!sourcePrefix.empty())
            {
                std::filesystem::path sourceAssetPath = sourcePrefix / path;
                if (std::filesystem::exists(sourceAssetPath))
                    return sourceAssetPath.string();
            }

            std::filesystem::path sceneRelativePath = sceneFile.parent_path() / path;
            if (std::filesystem::exists(sceneRelativePath))
                return sceneRelativePath.string();

            return path.string();
        }

        void RebuildHierarchyChildren(World& world)
        {
            std::vector<std::pair<EntityId, EntityId>> links;

            world.ForEach<HierarchyComponent>(
                [&links, &world](EntityId entity, HierarchyComponent& hierarchy)
                {
                    hierarchy.children.clear();

                    if (hierarchy.parent == kInvalidEntity || !world.IsAlive(hierarchy.parent))
                        return;

                    links.emplace_back(hierarchy.parent, entity);
                });

            for (const auto& [parent, child] : links)
            {
                auto* parentHierarchy = world.GetComponent<HierarchyComponent>(parent);
                if (!parentHierarchy)
                    parentHierarchy = &world.AddComponent<HierarchyComponent>(parent);

                parentHierarchy->children.push_back(child);
            }
        }
    }

    bool SceneSerializer::Save(World& world, const std::string& filePath) const
    {
        const std::filesystem::path path(filePath);
        if (path.has_parent_path())
            std::filesystem::create_directories(path.parent_path());

        Json root;
        root["version"] = 1;
        root["entities"] = Json::array();

        const auto entities = world.GetEntities();
        for (EntityId entity : entities)
        {
            Json node;
            node["id"] = entity;

            if (const auto* tag = world.GetComponent<TagComponent>(entity))
                node["tag"] = Json{ { "name", tag->name } };

            if (const auto* transform = world.GetComponent<TransformComponent>(entity))
                node["transform"] = WriteTransform(*transform);

            if (const auto* spin = world.GetComponent<SpinComponent>(entity))
                node["spin"] = Json{ { "degreesPerSecondZ", spin->degreesPerSecondZ } };

            if (const auto* mesh = world.GetComponent<MeshRendererComponent>(entity))
            {
                const Color4 color = mesh->material.baseColor;
                node["meshRenderer"] = Json{
                    { "primitive", PrimitiveToString(mesh->mesh.primitive) },
                    { "meshPath", mesh->meshResourcePath.empty() ? mesh->mesh.sourcePath : mesh->meshResourcePath },
                    { "materialPath", mesh->materialResourcePath },
                    { "shaderPath", NarrowPath(mesh->material.shaderPath) },
                    { "texturePath", mesh->material.texturePath },
                    { "color", Json::array({ color.r, color.g, color.b, color.a }) }
                };
            }

            if (const auto* hierarchy = world.GetComponent<HierarchyComponent>(entity))
            {
                node["hierarchy"] = Json{
                    { "parent", hierarchy->parent },
                    { "children", hierarchy->children }
                };
            }

            if (const auto* camera = world.GetComponent<CameraComponent>(entity))
            {
                node["camera"] = Json{
                    { "primary", camera->primary },
                    { "orthographic", camera->orthographic },
                    { "zoom", camera->zoom },
                    { "viewHalfWidth", camera->viewHalfWidth },
                    { "viewHalfHeight", camera->viewHalfHeight },
                    { "fovYRadians", camera->fovYRadians },
                    { "nearPlane", camera->nearPlane },
                    { "farPlane", camera->farPlane },
                    { "moveSpeed", camera->moveSpeed },
                    { "zoomSpeed", camera->zoomSpeed },
                    { "rotateSpeed", camera->rotateSpeed }
                };
            }

            if (const auto* rigidbody = world.GetComponent<RigidbodyComponent>(entity))
            {
                node["rigidbody"] = Json{
                    { "velocity", WriteVector3(rigidbody->velocity) },
                    { "acceleration", WriteVector3(rigidbody->acceleration) },
                    { "mass", rigidbody->mass },
                    { "useGravity", rigidbody->useGravity },
                    { "isStatic", rigidbody->isStatic },
                    { "linearDamping", rigidbody->linearDamping }
                };
            }

            if (const auto* collider = world.GetComponent<ColliderComponent>(entity))
            {
                node["collider"] = Json{
                    { "type", ColliderTypeToString(collider->type) },
                    { "halfExtents", WriteVector3(collider->halfExtents) },
                    { "radius", collider->radius },
                    { "offset", WriteVector3(collider->offset) },
                    { "isTrigger", collider->isTrigger },
                    { "bounciness", collider->bounciness },
                    { "friction", collider->friction }
                };
            }

            if (const auto* controller = world.GetComponent<PlayerControllerComponent>(entity))
            {
                node["playerController"] = Json{
                    { "moveSpeed", controller->moveSpeed },
                    { "jumpSpeed", controller->jumpSpeed }
                };
            }

            root["entities"].push_back(std::move(node));
        }

        std::ofstream out(filePath, std::ios::trunc);
        if (!out.is_open())
        {
            UWU_ENGINE_WARN("[SceneSerializer] Cannot open '{}' for writing", filePath);
            return false;
        }

        out << root.dump(2) << '\n';
        UWU_ENGINE_INFO("[SceneSerializer] Saved scene to '{}'", filePath);
        return true;
    }

    bool SceneSerializer::Read(const std::string& filePath, SceneAsset& scene, std::string& error)
    {
        UWU_PROFILE_ZONE("Read and parse scene");
        std::ifstream file(filePath);
        if (!file.is_open())
        {
            error = "cannot open scene file";
            return false;
        }

        Json root = Json::parse(file);
        auto entities = root.is_object() ? root.find("entities") : root.end();
        if (entities == root.end() || !entities->is_array())
        {
            error = "scene has no entities array";
            return false;
        }

        using PathCache = std::unordered_map<std::string, std::string>;
        PathCache meshes, textures, materials, shaders;
        std::unordered_set<EntityId> ids;
        for (Json& entity : *entities)
        {
            const auto id = ReadEntityId(entity, "id", static_cast<EntityId>(ids.size() + 1));
            if (!entity.is_object() || id == kInvalidEntity || !ids.insert(id).second)
            {
                error = "scene contains an invalid or duplicate entity ID";
                return false;
            }
            entity["id"] = id;
            auto mesh = entity.find("meshRenderer");
            if (mesh == entity.end() || !mesh->is_object())
                continue;

            auto resolve = [&](const char* key, PathCache& cache, std::vector<std::string>& paths)
            {
                const auto path = ReadString(*mesh, key);
                if (path.empty())
                    return;
                auto [entry, inserted] = cache.try_emplace(path);
                if (inserted)
                {
                    entry->second = ResolveSceneAssetPath(filePath, path);
                    paths.push_back(entry->second);
                }
                (*mesh)[key] = entry->second;
            };
            resolve("meshPath", meshes, scene.meshes);
            resolve("texturePath", textures, scene.textures);
            resolve("materialPath", materials, scene.materials);
            resolve("shaderPath", shaders, scene.shaders);
        }
        scene.document = std::make_shared<SceneDocument>(SceneDocument{ std::move(*entities) });
        return true;
    }

    bool SceneSerializer::Apply(World& world, const SceneAsset& scene, const std::wstring& fallbackShaderPath) const
    {
        UWU_PROFILE_ZONE("Apply scene to ECS");
        if (!scene.document)
            return false;

        const auto& entities = scene.document->entities;

        world.Clear();

        std::unordered_map<EntityId, EntityId> remap;
        remap.reserve(entities.size());
        for (const auto& node : entities)
        {
            const auto oldId = node.at("id").get<EntityId>();
            remap[oldId] = world.CreateEntity();
        }

        for (const auto& node : entities)
        {
            const auto oldId = node.at("id").get<EntityId>();
            const EntityId entity = remap.at(oldId);

            const Json* tag = FindMember(node, "tag");
            if (tag && tag->is_object())
                world.AddComponent<TagComponent>(entity, TagComponent{ ReadString(*tag, "name", "Entity") });

            const Json* transform = FindMember(node, "transform");
            if (transform && transform->is_object())
                world.AddComponent<TransformComponent>(entity, ReadTransform(*transform));

            const Json* spin = FindMember(node, "spin");
            if (spin && spin->is_object())
            {
                const float speed = ReadFloat(*spin, "degreesPerSecondZ", 0.0f);
                if (std::isfinite(speed))
                    world.AddComponent<SpinComponent>(entity, SpinComponent{ speed });
            }

            const Json* meshRenderer = FindMember(node, "meshRenderer");
            if (meshRenderer && meshRenderer->is_object())
            {
                const Json* colorValue = FindMember(*meshRenderer, "color");
                const Color4 color = colorValue ? ReadColor(*colorValue) : Color4{};
                const PrimitiveType primitive = PrimitiveFromString(
                    ReadString(*meshRenderer, "primitive", "Triangle"));

                MeshData mesh = MeshFactory::CreatePrimitive(primitive, color);

                const std::string meshPath = ReadString(*meshRenderer, "meshPath");
                const std::string texturePath = ReadString(*meshRenderer, "texturePath");
                const std::string materialPath = ReadString(*meshRenderer, "materialPath");

                mesh.sourcePath = meshPath;

                MaterialDesc material;
                material.baseColor = color;
                material.texturePath = texturePath;

                const std::string shaderPath = ReadString(*meshRenderer, "shaderPath");
                material.shaderPath = shaderPath.empty() ? fallbackShaderPath : WidenPath(shaderPath);

                auto& component = world.AddComponent<MeshRendererComponent>(
                    entity,
                    MeshRendererComponent{ std::move(mesh), std::move(material) });
                component.meshResourcePath = meshPath;
                component.materialResourcePath = materialPath;
            }

            const Json* camera = FindMember(node, "camera");
            if (camera && camera->is_object())
            {
                CameraComponent component;
                component.primary = ReadBool(*camera, "primary", true);
                component.orthographic = ReadBool(*camera, "orthographic", true);
                component.zoom = std::clamp(ReadFloat(*camera, "zoom", 1.0f), 0.25f, 4.0f);
                component.viewHalfWidth = ReadFloat(*camera, "viewHalfWidth", 1.8f);
                component.viewHalfHeight = ReadFloat(*camera, "viewHalfHeight", 1.0f);
                component.fovYRadians = ReadFloat(*camera, "fovYRadians", 1.04719755f);
                component.nearPlane = ReadFloat(*camera, "nearPlane", 0.001f);
                component.farPlane = ReadFloat(*camera, "farPlane", 1000.0f);
                component.moveSpeed = ReadFloat(*camera, "moveSpeed", 0.8f);
                component.zoomSpeed = ReadFloat(*camera, "zoomSpeed", 1.0f);
                component.rotateSpeed = ReadFloat(*camera, "rotateSpeed", 0.012f);
                world.AddComponent<CameraComponent>(entity, component);
            }

            const Json* rigidbody = FindMember(node, "rigidbody");
            if (rigidbody && rigidbody->is_object())
            {
                RigidbodyComponent component;
                if (const Json* velocity = FindMember(*rigidbody, "velocity"))
                    component.velocity = ReadVector3(*velocity);
                if (const Json* acceleration = FindMember(*rigidbody, "acceleration"))
                    component.acceleration = ReadVector3(*acceleration);
                component.mass = ReadFloat(*rigidbody, "mass", 1.0f);
                component.useGravity = ReadBool(*rigidbody, "useGravity", true);
                component.isStatic = ReadBool(*rigidbody, "isStatic", false);
                component.linearDamping = ReadFloat(*rigidbody, "linearDamping", 0.0f);
                world.AddComponent<RigidbodyComponent>(entity, component);
            }

            const Json* collider = FindMember(node, "collider");
            if (collider && collider->is_object())
            {
                ColliderComponent component;
                component.type = ColliderTypeFromString(ReadString(*collider, "type", "Box"));
                if (const Json* halfExtents = FindMember(*collider, "halfExtents"))
                    component.halfExtents = ReadVector3(*halfExtents, Vector3{ 0.5f, 0.5f, 0.5f });
                component.radius = ReadFloat(*collider, "radius", 0.5f);
                if (const Json* offset = FindMember(*collider, "offset"))
                    component.offset = ReadVector3(*offset);
                component.isTrigger = ReadBool(*collider, "isTrigger", false);
                component.bounciness = ReadFloat(*collider, "bounciness", 0.0f);
                component.friction = ReadFloat(*collider, "friction", 0.2f);
                world.AddComponent<ColliderComponent>(entity, component);
            }

            const Json* playerController = FindMember(node, "playerController");
            if (playerController && playerController->is_object())
            {
                PlayerControllerComponent component;
                component.moveSpeed = ReadFloat(*playerController, "moveSpeed", 1.4f);
                component.jumpSpeed = ReadFloat(*playerController, "jumpSpeed", 3.0f);
                world.AddComponent<PlayerControllerComponent>(entity, component);
            }
        }

        for (const auto& node : entities)
        {
            const Json* hierarchy = FindMember(node, "hierarchy");
            if (!hierarchy || !hierarchy->is_object())
                continue;

            const auto oldId = node.at("id").get<EntityId>();
            const EntityId entity = remap.at(oldId);
            auto& component = world.AddComponent<HierarchyComponent>(entity);

            const auto oldParent = ReadEntityId(*hierarchy, "parent", kInvalidEntity);
            auto parentIt = remap.find(oldParent);
            component.parent = parentIt != remap.end() ? parentIt->second : kInvalidEntity;
        }

        RebuildHierarchyChildren(world);
        UWU_ENGINE_INFO("[SceneSerializer] Applied scene ({} entities)", world.EntityCount());
        return true;
    }
}
