#pragma once

#ifndef GLM_FORCE_LEFT_HANDED
#define GLM_FORCE_LEFT_HANDED
#endif

#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif

#ifndef GLM_FORCE_RADIANS
#define GLM_FORCE_RADIANS
#endif

#include <glm/glm.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <numbers>

namespace UwU_Engine
{
    using Vector2 = glm::vec2;
    using Vector3 = glm::vec3;
    using Vector4 = glm::vec4;
    using Matrix4 = glm::mat4;
    using Quaternion = glm::quat;

    inline float Dot(const Vector3& a, const Vector3& b)
    {
        return glm::dot(a, b);
    }

    inline float LengthSquared(const Vector3& value)
    {
        return glm::dot(value, value);
    }

    inline float Length(const Vector3& value)
    {
        return glm::length(value);
    }

    inline Vector3 Normalize(const Vector3& value, const Vector3& fallback = Vector3{ 0.0f, 1.0f, 0.0f })
    {
        return LengthSquared(value) > 0.000001f ? glm::normalize(value) : fallback;
    }

    inline Vector3 Clamp(const Vector3& value, const Vector3& minValue, const Vector3& maxValue)
    {
        return glm::clamp(value, minValue, maxValue);
    }

    // Column vectors: local X, then Y, then Z. Angles are in radians.
    inline Matrix4 RotationMatrix(float rotationX, float rotationY, float rotationZ)
    {
        Matrix4 rotation{ 1.0f };
        rotation = glm::rotate(rotation, rotationZ, Vector3{ 0.0f, 0.0f, 1.0f });
        rotation = glm::rotate(rotation, rotationY, Vector3{ 0.0f, 1.0f, 0.0f });
        rotation = glm::rotate(rotation, rotationX, Vector3{ 1.0f, 0.0f, 0.0f });
        return rotation;
    }

    inline Matrix4 RotationMatrix(const Vector3& euler)
    {
        return RotationMatrix(euler.x, euler.y, euler.z);
    }

    // Invert Rz * Ry * Rx. Pick the equivalent angles nearest the previous
    // values so that dragging Y past 90 degrees does not flip X and Z by 180.
    inline Vector3 EulerAnglesXYZ(const Matrix4& rotation, const Vector3& previous = Vector3{ 0.0f })
    {
        constexpr float pi = std::numbers::pi_v<float>;
        const auto nearPrevious = [&](Vector3 angles)
        {
            for (int i = 0; i < 3; ++i)
                angles[i] = previous[i] + std::remainder(angles[i] - previous[i], 2.0f * pi);
            return angles;
        };
        const float cosY = std::hypot(rotation[0].x, rotation[0].y);
        const float y = std::atan2(-rotation[0].z, cosY);
        if (cosY < 1e-6f)
        {
            // At +/-90 degrees only X -/+ Z is observable. Keep Z fixed.
            const float x = std::atan2(-rotation[2].y, rotation[1].y)
                + (y > 0.0f ? previous.z : -previous.z);
            return nearPrevious({ x, y, previous.z });
        }
        const float x = std::atan2(rotation[1].z, rotation[2].z);
        const float z = std::atan2(rotation[0].y, rotation[0].x);
        const auto a = nearPrevious({ x, y, z });
        const auto b = nearPrevious({ x + pi, pi - y, z + pi });
        return LengthSquared(a - previous) <= LengthSquared(b - previous) ? a : b;
    }

    inline Vector3 TransformDirection(const Matrix4& matrix, const Vector3& direction)
    {
        return Vector3{ matrix * Vector4{ direction, 0.0f } };
    }
}
