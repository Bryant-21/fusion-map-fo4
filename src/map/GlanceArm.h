#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

// Poses hold camera-space rotations for the arm chain, so the Pip-Boy stays put in view whatever the weapon animation
// does to the chest, and local rotations for the fingers. Authored by tools/author_glance_arm.py into GlanceArmClips.h.
namespace fo76mm::glance_arm {
    // Unit quaternion (x, y, z, w); column vectors, the convention of Havok and of NiMatrix3.
    struct Quat {
        float x = 0, y = 0, z = 0, w = 1;
    };

    inline constexpr std::size_t kBoneCount = 20;
    using Pose = std::array<Quat, kBoneCount>;

    struct Key {
        float time;
        const Pose* pose;
        float weight;  // 0 leaves the animated arm, 1 is the pose
    };

    inline Quat Multiply(Quat a, Quat b) {
        return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }

    inline Quat Conjugate(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }

    inline Quat Slerp(Quat a, Quat b, float t) {
        float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        if (dot < 0) {
            b = {-b.x, -b.y, -b.z, -b.w};
            dot = -dot;
        }
        float wa = 1 - t, wb = t;
        if (dot < 0.9995F) {
            const float angle = std::acos(std::min(dot, 1.0F));
            const float sine = std::sin(angle);
            wa = std::sin((1 - t) * angle) / sine;
            wb = std::sin(t * angle) / sine;
        }
        Quat q{wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z, wa * a.w + wb * b.w};
        const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        return {q.x / length, q.y / length, q.z / length, q.w / length};
    }

    // m[row][column].
    inline Quat FromMatrix(const float (&m)[3][3]) {
        const float trace = m[0][0] + m[1][1] + m[2][2];
        Quat q;
        if (trace > 0) {
            const float s = std::sqrt(trace + 1) * 2;
            q = {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, s / 4};
        } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
            const float s = std::sqrt(1 + m[0][0] - m[1][1] - m[2][2]) * 2;
            q = {s / 4, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
        } else if (m[1][1] > m[2][2]) {
            const float s = std::sqrt(1 + m[1][1] - m[0][0] - m[2][2]) * 2;
            q = {(m[0][1] + m[1][0]) / s, s / 4, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
        } else {
            const float s = std::sqrt(1 + m[2][2] - m[0][0] - m[1][1]) * 2;
            q = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, s / 4, (m[1][0] - m[0][1]) / s};
        }
        const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        return {q.x / length, q.y / length, q.z / length, q.w / length};
    }

    inline void ToMatrix(Quat q, float (&m)[3][3]) {
        const float x = q.x, y = q.y, z = q.z, w = q.w;
        m[0][0] = 1 - 2 * (y * y + z * z), m[0][1] = 2 * (x * y - z * w), m[0][2] = 2 * (x * z + y * w);
        m[1][0] = 2 * (x * y + z * w), m[1][1] = 1 - 2 * (x * x + z * z), m[1][2] = 2 * (y * z - x * w);
        m[2][0] = 2 * (x * z - y * w), m[2][1] = 2 * (y * z + x * w), m[2][2] = 1 - 2 * (x * x + y * y);
    }

    struct Sample {
        Pose pose{};
        float weight = 0;
    };

    inline float Duration(std::span<const Key> keys) { return keys.back().time; }

    // Eased between keys; holds the last key past the end unless `loop`.
    inline Sample SampleClip(std::span<const Key> keys, float time, bool loop) {
        const float duration = Duration(keys);
        time = loop && duration > 0 ? std::fmod(std::max(time, 0.0F), duration) : std::clamp(time, 0.0F, duration);
        std::size_t next = 1;
        while (next + 1 < keys.size() && keys[next].time < time) ++next;
        const auto& a = keys[next - 1];
        const auto& b = keys[next];
        const float span = b.time - a.time;
        float t = span > 0 ? std::clamp((time - a.time) / span, 0.0F, 1.0F) : 1.0F;
        t = t * t * (3 - 2 * t);
        Sample sample;
        for (std::size_t i = 0; i < kBoneCount; ++i) sample.pose[i] = Slerp((*a.pose)[i], (*b.pose)[i], t);
        sample.weight = a.weight + (b.weight - a.weight) * t;
        return sample;
    }

    inline Quat AxisAngle(const float (&axis)[3], float radians) {
        const float s = std::sin(radians / 2) / std::hypot(axis[0], axis[1], axis[2]);
        return {axis[0] * s, axis[1] * s, axis[2] * s, std::cos(radians / 2)};
    }

    // While the Pip-Boy is up and the player moves, ground speed drives a bob and side sway (camera-space units, added
    // to the shoulder) and a turn about the forearm (radians). The arm rocks at a slow 0.6 to 1 cycle/s, not with the
    // feet, and sprinting rocks it no more than running.
    struct Stride {
        struct Motion {
            float right = 0, up = 0, turn = 0;
        };
        float phase = 0, speed = 0;

        Motion Advance(float distance, float dt) {
            constexpr float kTwoPi = 2 * std::numbers::pi_v<float>;
            if (dt <= 0) return {};
            distance = std::min(distance, 1000 * dt);  // teleports and fast travel don't count as steps
            speed += (distance / dt - speed) * (1 - std::exp(-dt / 0.2F));
            const float s = std::clamp(speed / 400, 0.0F, 1.0F);  // 1 = running
            phase = std::fmod(phase + dt * kTwoPi * (0.6F + 0.4F * s), kTwoPi);
            return {0.3F * s * std::sin(phase), 0.45F * s * std::sin(2 * phase), s * (4 + 2 * std::sin(phase)) * std::numbers::pi_v<float> / 180};
        }
    };

    // The hologram's glow (a share of full): steady but for a faint shimmer and a short dip about every 3 s.
    inline float HologramFlicker(double seconds) {
        const auto t = static_cast<float>(std::fmod(seconds, 600.0));
        const float shimmer = 0.04F * std::sin(t * 37.0F) * std::sin(t * 11.3F);
        return 0.96F + shimmer - (std::fmod(t, 3.1F) < 0.06F ? 0.25F : 0.0F);
    }

    // `live`: the animated local rotations, in clip bone order. The first `cameraSpaceBones` form a parent-to-child
    // chain whose first bone's parent has model rotation `chainParent`; `camera` is the Camera bone's model rotation.
    inline Pose Blend(Quat camera, Quat chainParent, const Pose& live, const Sample& sample, std::size_t cameraSpaceBones) {
        Pose out = live;
        Quat parent = chainParent;
        for (std::size_t i = 0; i < kBoneCount; ++i) {
            const Quat target = i < cameraSpaceBones ? Multiply(Conjugate(parent), Multiply(camera, sample.pose[i])) : sample.pose[i];
            out[i] = Slerp(live[i], target, sample.weight);
            if (i < cameraSpaceBones) parent = Multiply(parent, out[i]);
        }
        return out;
    }
}
