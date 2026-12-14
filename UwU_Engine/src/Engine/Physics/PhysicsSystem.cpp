#include "uwupch.h"
#include "PhysicsSystem.h"

#include "Engine/ECS/TransformHierarchy.h"
#include "Engine/Profiling.h"
#include "Engine/Jobs/JobSystem.h"

#include <bit>
#include <utility>

namespace UwU_Engine
{
    namespace
    {
        Vector3 ScaleOf(const TransformComponent& transform)
        {
            return {
                std::abs(transform.scaleX),
                std::abs(transform.scaleY),
                std::abs(transform.scaleZ)
            };
        }

        void Translate(TransformComponent& transform, const Vector3& delta)
        {
            transform.x += delta.x;
            transform.y += delta.y;
            transform.z += delta.z;
        }

        Matrix4 RotationOf(const TransformComponent& transform)
        {
            return RotationMatrix(
                transform.rotationX,
                transform.rotationY,
                transform.rotationZ);
        }

        Vector3 RotateVector(const Vector3& value, const Matrix4& rotation)
        {
            return TransformDirection(rotation, value);
        }

        Vector3 AxisOf(const Matrix4& rotation, int column)
        {
            return Normalize(Vector3{
                rotation[column][0],
                rotation[column][1],
                rotation[column][2]
                });
        }

        Vector3 BoxHalfExtentsOf(const TransformComponent& transform, const ColliderComponent& collider)
        {
            const Vector3 scale = ScaleOf(transform);
            return {
                collider.halfExtents.x * scale.x,
                collider.halfExtents.y * scale.y,
                collider.halfExtents.z * scale.z
            };
        }

        Vector3 RotatedHalfExtents(const Vector3& half, const Matrix4& rotation)
        {
            return {
                std::abs(rotation[0][0]) * half.x + std::abs(rotation[1][0]) * half.y + std::abs(rotation[2][0]) * half.z,
                std::abs(rotation[0][1]) * half.x + std::abs(rotation[1][1]) * half.y + std::abs(rotation[2][1]) * half.z,
                std::abs(rotation[0][2]) * half.x + std::abs(rotation[1][2]) * half.y + std::abs(rotation[2][2]) * half.z
            };
        }

        template<typename Range>
        void RunRanges(JobSystem* jobs, size_t count, uint32_t grain, uint32_t parallelThreshold, Range&& range)
        {
            if (count == 0)
                return;
            if (count > UINT32_MAX)
                throw std::length_error("Physics range exceeds scheduler capacity");
            const uint32_t size = static_cast<uint32_t>(count);
            if (!jobs || size < parallelThreshold)
            {
                range(0, size);
                return;
            }
            JobSystem::Handle handle;
            {
                UWU_PROFILE_ZONE("Physics dispatch");
                handle = jobs->Dispatch(size, grain, range, JobPriority::Frame);
            }
            UWU_PROFILE_ZONE("Physics wait");
            jobs->Wait(handle);
        }
    }

    void PhysicsSystem::ResetScene()
    {
        // The next World may reuse IDs. Keep gravity and registered listeners.
        m_contacts.clear();
        m_grounded.clear();
        m_previousPairs.clear();
        m_currentPairs.clear();
        m_bodies.clear();
        m_bodyIndices.clear();
        m_objects.clear();
    }

    void PhysicsSystem::FixedUpdate(World& world, float fixedDt)
    {
        FixedUpdate(world, fixedDt, nullptr);
    }

    void PhysicsSystem::FixedUpdate(World& world, float fixedDt, JobSystem* jobs)
    {
        UWU_PROFILE_ZONE("Physics step");
        if (fixedDt <= 0.0f)
            return;

        world.ForEach<PlayerControllerComponent>([&](EntityId id, PlayerControllerComponent& controller)
        {
            const bool jump = std::exchange(controller.jumpRequested, false);
            auto* body = world.GetComponent<RigidbodyComponent>(id);
            if (!body || body->isStatic || !world.HasComponent<TransformComponent>(id)) return;

            body->velocity.x = controller.moveInput.x * controller.moveSpeed;
            body->velocity.z = controller.moveInput.z * controller.moveSpeed;
            if (jump && IsGrounded(id)) body->velocity.y = controller.jumpSpeed;
        });

        Integrate(world, fixedDt, jobs);
        CollectObjects(world, jobs);
        FindContacts(jobs);
        Solve(jobs);
        Commit();
        PublishEvents();
        m_previousPairs.swap(m_currentPairs);
    }

    void PhysicsSystem::Integrate(World& world, float dt, JobSystem* jobs)
    {
        UWU_PROFILE_ZONE("Physics integrate");
        m_bodies.clear();
        m_bodyIndices.clear();
        world.ForEach<RigidbodyComponent>([&](EntityId id, RigidbodyComponent& body)
        {
            if (body.isStatic)
                return;
            auto* transform = world.GetComponent<TransformComponent>(id);
            m_bodyIndices.emplace(id, m_bodies.size());
            m_bodies.push_back({ id, transform, &body, transform ? *transform : TransformComponent{}, body });
        });

        RunRanges(jobs, m_bodies.size(), 64, 1024, [&](uint32_t begin, uint32_t end)
        {
            UWU_PROFILE_ZONE("Physics integrate range");
            for (uint32_t i = begin; i < end; ++i)
            {
                Body& state = m_bodies[i];
                if (!state.destinationTransform)
                    continue;
                auto& body = state.motion;
                Vector3 acceleration = body.acceleration;
                if (body.useGravity)
                    acceleration += m_gravity;
                body.velocity += acceleration * dt;
                if (body.linearDamping > 0.0f)
                    body.velocity *= std::clamp(1.0f - body.linearDamping * dt, 0.0f, 1.0f);
                Translate(state.local, body.velocity * dt);
                body.acceleration = {};
            }
        });
    }

    void PhysicsSystem::CollectObjects(World& world, JobSystem* jobs)
    {
        UWU_PROFILE_ZONE("Physics collider snapshot");
        m_objects.clear();
        auto findLocal = [&](EntityId id) -> const TransformComponent*
        {
            const auto it = m_bodyIndices.find(id);
            return it == m_bodyIndices.end() ? world.GetComponent<TransformComponent>(id)
                : (m_bodies[it->second].destinationTransform ? &m_bodies[it->second].local : nullptr);
        };
        world.ForEach<TransformComponent, ColliderComponent>([&](EntityId id, const auto& transform, const auto& collider)
        {
            const auto it = m_bodyIndices.find(id);
            Body* body = it == m_bodyIndices.end() ? nullptr : &m_bodies[it->second];
            const auto* motion = body ? &body->motion : world.GetComponent<RigidbodyComponent>(id);
            const float inverseMass = body && body->motion.mass > 0.0f
                ? 1.0f / (std::max)(body->motion.mass, 0.0001f) : 0.0f;
            m_objects.push_back({ id, collider, inverseMass > 0 ? body : nullptr, inverseMass,
                motion ? motion->velocity : Vector3{},
                BuildWorldTransform(world, id, body ? body->local : transform, findLocal) });
        });

        RunRanges(jobs, m_objects.size(), 48, 512, [&](uint32_t begin, uint32_t end)
        {
            UWU_PROFILE_ZONE("Physics geometry range");
            for (uint32_t i = begin; i < end; ++i)
            {
                auto& object = m_objects[i];
                const auto& t = object.worldTransform;
                const bool aligned = t.rotationX == 0 && t.rotationY == 0 && t.rotationZ == 0;
                const Matrix4 rotation = aligned ? Matrix4{ 1.0f } : RotationOf(t);
                const Vector3 center = Vector3{ t.x, t.y, t.z } + RotateVector(object.collider.offset * ScaleOf(t), rotation);
                if (object.collider.type == ColliderType::Sphere)
                    object.bounds = { center, Vector3{ ComputeWorldSphereRadius(t, object.collider) } };
                else
                {
                    object.boxHalf = BoxHalfExtentsOf(t, object.collider);
                    object.bounds = { center, RotatedHalfExtents(object.boxHalf, rotation) };
                    for (int axis = 0; axis < 3; ++axis)
                        object.axes[axis] = AxisOf(rotation, axis);
                }
                // Round the broad phase outward. A sphere's closest-point test can round
                // a separation of a few ulps back to exact tangency.
                const Vector3 padding = (glm::abs(center) + glm::abs(object.bounds.halfExtents) + Vector3{ 1.0f })
                    * (8.0f * std::numeric_limits<float>::epsilon());
                const auto lo = object.bounds.Min() - padding;
                const auto hi = object.bounds.Max() + padding;
                object.minZ = lo.z;
                object.maxZ = hi.z;
                object.projection = { lo.x, lo.y, hi.x, hi.y };
            }
        });
    }

    void PhysicsSystem::FindContacts(JobSystem* jobs)
    {
        UWU_PROFILE_ZONE("Physics find contacts");
        {
            UWU_PROFILE_ZONE("Physics build grid");
            m_grid.Clear();
            m_largeObjects.clear();
            for (uint32_t i = 0; i < m_objects.size(); ++i)
            {
                auto& object = m_objects[i];
                object.inGrid = m_grid.CanIndex(object.projection, 1024);
                if (object.inGrid)
                {
                    object.minCellX = m_grid.ToCell(object.projection.minX);
                    object.minCellY = m_grid.ToCell(object.projection.minY);
                    m_grid.Insert(i, object.projection);
                }
                else
                    m_largeObjects.push_back(i);
            }
        }

        constexpr uint32_t blockSize = 16;
        const size_t blockCount = (m_objects.size() + blockSize - 1) / blockSize;
        m_blocks.resize(blockCount);
        RunRanges(jobs, blockCount, 2, 8, [&](uint32_t begin, uint32_t end)
        {
            UWU_PROFILE_ZONE("Physics query range");
            for (uint32_t blockIndex = begin; blockIndex < end; ++blockIndex)
            {
                auto& block = m_blocks[blockIndex];
                block.hits.clear();
                block.candidates = 0;
                const size_t last = (std::min)(m_objects.size(), (size_t(blockIndex) + 1) * blockSize);
                for (uint32_t i = blockIndex * blockSize; i < last; ++i)
                {
                    const auto& a = m_objects[i];
                    auto checkPair = [&](uint32_t j)
                    {
                        const auto& b = m_objects[j];
                        if (a.entity >= b.entity || !a.projection.Intersects(b.projection)
                            || a.minZ > b.maxZ || a.maxZ < b.minZ)
                            return;
                        PhysicsContact contact;
#ifdef TRACY_ENABLE
                        ++block.candidates;
#endif
                        if (DetectCollision(a, b, contact))
                        {
                            contact.trigger = a.collider.isTrigger || b.collider.isTrigger;
                            block.hits.push_back({ i, j, contact });
                        }
                    };
                    if (!a.inGrid)
                    {
                        for (uint32_t j = 0; j < m_objects.size(); ++j)
                            checkPair(j);
                        continue;
                    }
                    m_grid.ForEachCellEntry(a.projection, [&](uint32_t j, int x, int y)
                    {
                        const auto& b = m_objects[j];
                        // The lower corner of the shared cell range owns this pair.
                        if (x == (std::max)(a.minCellX, b.minCellX) && y == (std::max)(a.minCellY, b.minCellY))
                            checkPair(j);
                    });
                    for (uint32_t j : m_largeObjects)
                        checkPair(j);
                }
            }
        });
        m_hits.clear();
        for (const auto& block : m_blocks)
            m_hits.insert(m_hits.end(), block.hits.begin(), block.hits.end());
        const auto key = [](const Hit& hit) { return MakePairKey(hit.contact.a, hit.contact.b); };
        std::sort(m_hits.begin(), m_hits.end(), [&](const Hit& a, const Hit& b) { return key(a) < key(b); });
#ifdef TRACY_ENABLE
        uint64_t candidates = 0;
        for (const auto& block : m_blocks)
            candidates += block.candidates;
        UWU_PROFILE_PLOT("Physics candidates", int64_t(candidates));
#endif
        UWU_PROFILE_PLOT("Physics colliders", int64_t(m_objects.size()));
        UWU_PROFILE_PLOT("Physics contacts", int64_t(m_hits.size()));
    }

    uint64_t PhysicsSystem::Colors::Word(size_t index) const
    {
        if (index == 0)
            return first;
        return index <= extra.size() ? extra[index - 1] : 0;
    }

    void PhysicsSystem::Colors::Mark(size_t index, uint64_t bit)
    {
        if (index == 0)
            first |= bit;
        else
        {
            if (extra.size() < index)
                extra.resize(index);
            extra[index - 1] |= bit;
        }
    }

    void PhysicsSystem::Solve(JobSystem* jobs)
    {
        UWU_PROFILE_ZONE("Physics solve");
        size_t count = 0;
        {
            UWU_PROFILE_ZONE("Physics color contacts");
            m_colors.resize(m_objects.size());
            for (auto& colors : m_colors)
            {
                colors.first = 0;
                colors.extra.clear();
            }
            for (auto& batch : m_batches)
                batch.clear();
            for (uint32_t i = 0; i < m_hits.size(); ++i)
            {
                const auto& hit = m_hits[i];
                const bool writeA = m_objects[hit.a].body != nullptr;
                const bool writeB = m_objects[hit.b].body != nullptr;
                if (hit.contact.trigger || (!writeA && !writeB))
                    continue;
                auto& a = m_colors[hit.a];
                auto& b = m_colors[hit.b];
                size_t word = 0;
                uint64_t used = a.Word(word) | b.Word(word);
                while (used == UINT64_MAX)
                {
                    ++word;
                    used = a.Word(word) | b.Word(word);
                }
                const unsigned slot = std::countr_one(used);
                const uint64_t bit = uint64_t{ 1 } << slot;
                if (writeA) a.Mark(word, bit);
                if (writeB) b.Mark(word, bit);
                const size_t color = 64 * word + slot;
                if (m_batches.size() <= color)
                    m_batches.resize(color + 1);
                m_batches[color].push_back(i);
                count = (std::max)(count, color + 1);
            }
        }
        UWU_PROFILE_PLOT("Physics solver batches", int64_t(count));
        for (size_t color = 0; color < count; ++color)
        {
            const auto& batch = m_batches[color];
            UWU_PROFILE_PLOT("Physics batch width", int64_t(batch.size()));
            RunRanges(jobs, batch.size(), 32, 192, [&](uint32_t begin, uint32_t end)
            {
                UWU_PROFILE_ZONE("Physics impulse range");
                for (uint32_t i = begin; i < end; ++i)
                {
                    const auto& hit = m_hits[batch[i]];
                    ResolveCollision(hit.contact, m_objects[hit.a], m_objects[hit.b]);
                }
            });
        }
    }

    void PhysicsSystem::Commit()
    {
        UWU_PROFILE_ZONE("Physics commit");
        m_grounded.clear();
        for (auto& body : m_bodies)
        {
            if (body.destinationTransform)
                *body.destinationTransform = body.local;
            *body.destinationBody = body.motion;
            if (body.grounded)
                m_grounded.insert(body.entity);
        }
        m_contacts.clear();
        m_currentPairs.clear();
        for (const auto& hit : m_hits)
        {
            m_contacts.push_back(hit.contact);
            m_currentPairs.push_back(MakePairKey(hit.contact.a, hit.contact.b));
        }
    }

    void PhysicsSystem::AddEventListener(PhysicsEventListener listener)
    {
        m_listeners.push_back(std::move(listener));
    }

    void PhysicsSystem::ClearEventListeners()
    {
        m_listeners.clear();
    }

    bool PhysicsSystem::IsGrounded(EntityId entity) const
    {
        return m_grounded.find(entity) != m_grounded.end();
    }

    Aabb PhysicsSystem::ComputeWorldAabb(const TransformComponent& transform, const ColliderComponent& collider)
    {
        const Vector3 scale = ScaleOf(transform);
        const Vector3 center = ComputeWorldCenter(transform, collider);

        if (collider.type == ColliderType::Sphere)
        {
            const float radius = ComputeWorldSphereRadius(transform, collider);
            return Aabb{ center, Vector3{ radius, radius, radius } };
        }

        const Vector3 localHalf{
            collider.halfExtents.x * scale.x,
            collider.halfExtents.y * scale.y,
            collider.halfExtents.z * scale.z
        };

        const Matrix4 rotation = RotationOf(transform);

        return { center, RotatedHalfExtents(localHalf, rotation) };
    }

    Vector3 PhysicsSystem::ComputeWorldCenter(const TransformComponent& transform, const ColliderComponent& collider)
    {
        const Vector3 scale = ScaleOf(transform);
        const Vector3 scaledOffset{
            collider.offset.x * scale.x,
            collider.offset.y * scale.y,
            collider.offset.z * scale.z
        };
        const Vector3 rotatedOffset = RotateVector(scaledOffset, RotationOf(transform));
        return {
            transform.x + rotatedOffset.x,
            transform.y + rotatedOffset.y,
            transform.z + rotatedOffset.z
        };
    }

    float PhysicsSystem::ComputeWorldSphereRadius(const TransformComponent& transform, const ColliderComponent& collider)
    {
        const Vector3 scale = ScaleOf(transform);
        const float maxScale = (std::max)(scale.x, (std::max)(scale.y, scale.z));
        return collider.radius * maxScale;
    }

    bool PhysicsSystem::DetectCollision(const PhysicsObject& a, const PhysicsObject& b, PhysicsContact& outContact)
    {
        if (a.collider.type == ColliderType::Box && b.collider.type == ColliderType::Box)
            return DetectAabbVsAabb(a, b, outContact);

        if (a.collider.type == ColliderType::Sphere && b.collider.type == ColliderType::Sphere)
            return DetectSphereVsSphere(a, b, outContact);

        if (a.collider.type == ColliderType::Sphere && b.collider.type == ColliderType::Box)
            return DetectSphereVsBox(a, b, outContact);

        if (a.collider.type == ColliderType::Box && b.collider.type == ColliderType::Sphere)
        {
            if (!DetectSphereVsBox(b, a, outContact))
                return false;

            std::swap(outContact.a, outContact.b);
            outContact.normal *= -1.0f;
            return true;
        }

        return false;
    }

    bool PhysicsSystem::DetectAabbVsAabb(const PhysicsObject& a, const PhysicsObject& b, PhysicsContact& outContact)
    {
        const Aabb& aabbA = a.bounds;
        const Aabb& aabbB = b.bounds;
        const Vector3 delta = aabbA.center - aabbB.center;

        const float overlapX = (aabbA.halfExtents.x + aabbB.halfExtents.x) - std::abs(delta.x);
        const float overlapY = (aabbA.halfExtents.y + aabbB.halfExtents.y) - std::abs(delta.y);
        const float overlapZ = (aabbA.halfExtents.z + aabbB.halfExtents.z) - std::abs(delta.z);

        if (overlapX <= 0.0f || overlapY <= 0.0f || overlapZ <= 0.0f)
            return false;

        outContact.a = a.entity;
        outContact.b = b.entity;
        outContact.penetration = overlapX;
        outContact.normal = { delta.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f };

        if (overlapY < outContact.penetration)
        {
            outContact.penetration = overlapY;
            outContact.normal = { 0.0f, delta.y >= 0.0f ? 1.0f : -1.0f, 0.0f };
        }

        if (overlapZ < outContact.penetration)
        {
            outContact.penetration = overlapZ;
            outContact.normal = { 0.0f, 0.0f, delta.z >= 0.0f ? 1.0f : -1.0f };
        }

        return true;
    }

    bool PhysicsSystem::DetectSphereVsSphere(const PhysicsObject& a, const PhysicsObject& b, PhysicsContact& outContact)
    {
        const Vector3 centerA = a.bounds.center;
        const Vector3 centerB = b.bounds.center;
        const float radiusA = a.bounds.halfExtents.x;
        const float radiusB = b.bounds.halfExtents.x;
        const Vector3 delta = centerA - centerB;
        const float distanceSq = LengthSquared(delta);
        const float radiusSum = radiusA + radiusB;

        if (distanceSq >= radiusSum * radiusSum)
            return false;

        const float distance = std::sqrt((std::max)(distanceSq, 0.000001f));
        outContact.a = a.entity;
        outContact.b = b.entity;
        outContact.normal = distance > 0.00001f ? delta / distance : Vector3{ 0.0f, 1.0f, 0.0f };
        outContact.penetration = radiusSum - distance;
        return true;
    }

    bool PhysicsSystem::DetectSphereVsBox(const PhysicsObject& sphere, const PhysicsObject& box, PhysicsContact& outContact)
    {
        const Vector3 sphereCenter = sphere.bounds.center;
        const float radius = sphere.bounds.halfExtents.x;
        const Vector3 boxCenter = box.bounds.center;
        const auto& boxHalfExtents = box.boxHalf;
        const auto& axes = box.axes;

        const Vector3 centerDelta = sphereCenter - boxCenter;
        Vector3 closest = boxCenter;
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
        {
            const float projection = Dot(centerDelta, axes[axisIndex]);
            const float extent = boxHalfExtents[axisIndex];
            const float clamped = std::clamp(projection, -extent, extent);
            closest += axes[axisIndex] * clamped;
        }

        Vector3 delta = sphereCenter - closest;
        float distanceSq = LengthSquared(delta);

        if (distanceSq > radius * radius)
            return false;

        outContact.a = sphere.entity;
        outContact.b = box.entity;

        if (distanceSq > 0.000001f)
        {
            const float distance = std::sqrt(distanceSq);
            outContact.normal = delta / distance;
            outContact.penetration = radius - distance;
            return true;
        }

        float smallestRemaining = std::numeric_limits<float>::max();
        Vector3 normal = axes[1];
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
        {
            const float projection = Dot(centerDelta, axes[axisIndex]);
            const float remaining = boxHalfExtents[axisIndex] - std::abs(projection);
            if (remaining < smallestRemaining)
            {
                smallestRemaining = remaining;
                normal = axes[axisIndex] * (projection >= 0.0f ? 1.0f : -1.0f);
            }
        }

        outContact.penetration = smallestRemaining + radius;
        outContact.normal = normal;
        return true;
    }

    void PhysicsSystem::ResolveCollision(const PhysicsContact& contact, const PhysicsObject& a, const PhysicsObject& b)
    {
        const float invMassA = a.inverseMass;
        const float invMassB = b.inverseMass;
        const float invMassSum = invMassA + invMassB;
        if (invMassSum <= 0.0f)
            return;

        const float slop = 0.001f;
        const float percent = 0.85f;
        const Vector3 correction = contact.normal
            * ((std::max)(contact.penetration - slop, 0.0f) / invMassSum * percent);

        if (a.body)
        {
            const Vector3 delta = correction * invMassA;
            Translate(a.body->local, delta);
            if (delta.y > 0.0001f)
                a.body->grounded = true;
        }

        if (b.body)
        {
            const Vector3 delta = correction * -invMassB;
            Translate(b.body->local, delta);
            if (delta.y > 0.0001f)
                b.body->grounded = true;
        }

        Vector3 velocityA = a.body ? a.body->motion.velocity : a.fixedVelocity;
        Vector3 velocityB = b.body ? b.body->motion.velocity : b.fixedVelocity;
        const Vector3 relativeVelocity = velocityA - velocityB;
        const float velocityAlongNormal = Dot(relativeVelocity, contact.normal);
        if (velocityAlongNormal > 0.0f)
            return;

        const float restitution = (std::min)(a.collider.bounciness, b.collider.bounciness);
        const float impulseAmount = -(1.0f + restitution) * velocityAlongNormal / invMassSum;
        const Vector3 impulse = contact.normal * impulseAmount;

        if (a.body)
            a.body->motion.velocity += impulse * invMassA;

        if (b.body)
            b.body->motion.velocity -= impulse * invMassB;

        velocityA = a.body ? a.body->motion.velocity : a.fixedVelocity;
        velocityB = b.body ? b.body->motion.velocity : b.fixedVelocity;
        const Vector3 newRelativeVelocity = velocityA - velocityB;
        Vector3 tangent = newRelativeVelocity - contact.normal * Dot(newRelativeVelocity, contact.normal);
        if (LengthSquared(tangent) <= 0.000001f)
            return;

        tangent = Normalize(tangent);
        const float friction = std::sqrt(a.collider.friction * b.collider.friction);
        const float frictionImpulseAmount = -Dot(newRelativeVelocity, tangent) / invMassSum;
        const Vector3 frictionImpulse = tangent * (frictionImpulseAmount * friction);

        if (a.body)
            a.body->motion.velocity += frictionImpulse * invMassA;

        if (b.body)
            b.body->motion.velocity -= frictionImpulse * invMassB;

        auto stabilizeRestingContact = [](RigidbodyComponent& body, const Vector3& outwardNormal)
            {
                const float normalSpeed = Dot(body.velocity, outwardNormal);
                if (normalSpeed < 0.0f && std::abs(normalSpeed) < 0.35f)
                    body.velocity -= outwardNormal * normalSpeed;
            };

        if (invMassA > 0.0f)
            stabilizeRestingContact(a.body->motion, contact.normal);

        if (invMassB > 0.0f)
            stabilizeRestingContact(b.body->motion, contact.normal * -1.0f);
    }

    void PhysicsSystem::PublishEvents()
    {
        UWU_PROFILE_ZONE("Physics publish events");
        auto previous = m_previousPairs.begin();
        for (const PhysicsContact& contact : m_contacts)
        {
            const PairKey key = MakePairKey(contact.a, contact.b);
            while (previous != m_previousPairs.end() && *previous < key)
                ++previous;
            const bool alreadyTouching = previous != m_previousPairs.end() && *previous == key;
            PhysicsEvent event;
            event.contact = contact;
            if (contact.trigger)
                event.kind = alreadyTouching ? PhysicsEventKind::TriggerStay : PhysicsEventKind::TriggerEnter;
            else
                event.kind = alreadyTouching ? PhysicsEventKind::CollisionStay : PhysicsEventKind::CollisionEnter;
            Publish(event);
        }

        auto current = m_currentPairs.begin();
        for (PairKey key : m_previousPairs)
        {
            while (current != m_currentPairs.end() && *current < key)
                ++current;
            if (current != m_currentPairs.end() && *current == key)
                continue;

            const EntityId a = static_cast<EntityId>(key >> 32);
            const EntityId b = static_cast<EntityId>(key & 0xffffffffu);
            Publish(PhysicsEvent{ PhysicsEventKind::CollisionExit, PhysicsContact{ a, b } });
        }
    }

    void PhysicsSystem::Publish(const PhysicsEvent& event) const
    {
        for (const auto& listener : m_listeners)
            listener(event);
    }

    PhysicsSystem::PairKey PhysicsSystem::MakePairKey(EntityId a, EntityId b)
    {
        if (a > b)
            std::swap(a, b);

        return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
    }
}
