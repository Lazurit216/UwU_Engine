#pragma once

#include "Engine/ECS/Components.h"
#include "Engine/ECS/System.h"
#include "Engine/ECS/SpatialGrid.h"
#include "Engine/Physics/PhysicsTypes.h"

namespace UwU_Engine
{
    class JobSystem;

    class PhysicsSystem final : public ISystem
    {
    public:
        using PhysicsEventListener = std::function<void(const PhysicsEvent&)>;

        void Update(World& world, float dt) override { FixedUpdate(world, dt); }
        void FixedUpdate(World& world, float fixedDt);
        void FixedUpdate(World& world, float fixedDt, JobSystem* jobs);

        void ResetScene();
        void SetGravity(Vector3 gravity) { m_gravity = gravity; }
        void AddEventListener(PhysicsEventListener listener);
        void ClearEventListeners();

        const std::vector<PhysicsContact>& GetContacts() const { return m_contacts; }
        bool IsGrounded(EntityId entity) const;

        static Aabb ComputeWorldAabb(const TransformComponent& transform, const ColliderComponent& collider);
        static Vector3 ComputeWorldCenter(const TransformComponent& transform, const ColliderComponent& collider);
        static float ComputeWorldSphereRadius(const TransformComponent& transform, const ColliderComponent& collider);

    private:
        struct Body
        {
            EntityId entity;
            TransformComponent* destinationTransform;
            RigidbodyComponent* destinationBody;
            TransformComponent local;
            RigidbodyComponent motion;
            bool grounded = false;
        };

        struct PhysicsObject
        {
            EntityId entity;
            ColliderComponent collider;
            Body* body; // Only non-null for a writable solver endpoint in the step buffer.
            float inverseMass;
            Vector3 fixedVelocity;
            TransformComponent worldTransform;
            Aabb bounds;
            Vector3 boxHalf;
            std::array<Vector3, 3> axes;
            SpatialBounds2D projection;
            float minZ = 0.0f, maxZ = 0.0f;
            int minCellX = 0;
            int minCellY = 0;
            bool inGrid = false;
        };

        struct Hit
        {
            uint32_t a, b;
            PhysicsContact contact;
        };

        struct Block
        {
            std::vector<Hit> hits;
            uint64_t candidates = 0;
        };

        struct Colors
        {
            uint64_t first = 0;
            std::vector<uint64_t> extra;
            uint64_t Word(size_t index) const;
            void Mark(size_t index, uint64_t bit);
        };

        using PairKey = uint64_t;
        void Integrate(World& world, float dt, JobSystem* jobs);
        void CollectObjects(World& world, JobSystem* jobs);
        void FindContacts(JobSystem* jobs);
        void Solve(JobSystem* jobs);
        void Commit();

        static bool DetectCollision(const PhysicsObject& a, const PhysicsObject& b, PhysicsContact& contact);
        static bool DetectAabbVsAabb(const PhysicsObject& a, const PhysicsObject& b, PhysicsContact& contact);
        static bool DetectSphereVsSphere(const PhysicsObject& a, const PhysicsObject& b, PhysicsContact& contact);
        static bool DetectSphereVsBox(const PhysicsObject& sphere, const PhysicsObject& box, PhysicsContact& contact);
        static void ResolveCollision(const PhysicsContact& contact, const PhysicsObject& a, const PhysicsObject& b);
        void PublishEvents();
        void Publish(const PhysicsEvent& event) const;
        static PairKey MakePairKey(EntityId a, EntityId b);

        std::vector<Body> m_bodies;
        std::unordered_map<EntityId, size_t> m_bodyIndices;
        std::vector<PhysicsObject> m_objects;
        SpatialGrid m_grid;
        std::vector<uint32_t> m_largeObjects;
        std::vector<Block> m_blocks;
        std::vector<Hit> m_hits;
        std::vector<Colors> m_colors;
        std::vector<std::vector<uint32_t>> m_batches;
        Vector3 m_gravity{ 0.0f, -9.81f, 0.0f };
        std::vector<PhysicsContact> m_contacts;
        std::unordered_set<EntityId> m_grounded;
        std::vector<PairKey> m_previousPairs;
        std::vector<PairKey> m_currentPairs;
        std::vector<PhysicsEventListener> m_listeners;
    };
}
