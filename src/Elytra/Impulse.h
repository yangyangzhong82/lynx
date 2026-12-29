#pragma once

#include "ll/api/network/packet/Packet.h"
#include "mc/deps/core/utility/BinaryStream.h"
#include "mc/world/actor/player/Player.h"
#include <algorithm>
#include <cmath>

namespace my_mod::gear {
inline float lengthOf(Vec3 const& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

struct Impulse {
    enum Mode : unsigned { Boost, Pull, Swing };
    unsigned mode = Boost;
    unsigned ticks = 0;
    float speed = 1;
    float acceleration = 1;
    float horizontal = 1;
    float vertical = 1;
    Vec3 anchor{0, 0, 0};
    bool requireGliding = true;
    bool resetFall = false;

    // 两端在同一位置更新速度，碰撞和鞘翅原有的位移倍率仍由游戏移动阶段处理。
    bool advance(Player& player) {
        if (!ticks || !player.isAlive() || player.isSpectator() || player.getVehicle()) return false;
        --ticks;
        Vec3 velocity = player.getPosDelta();
        if (mode == Boost) {
            if (requireGliding && !player.isGliding()) return false;
            auto const look = player.getViewVector(1);
            float const gain = std::min(1.f, acceleration * 0.25f);
            velocity.x += (look.x * speed * horizontal - velocity.x) * gain;
            velocity.z += (look.z * speed * horizontal - velocity.z) * gain;
            velocity.y += (look.y * speed * vertical - velocity.y) * gain;
        } else {
            auto const pos = player.getPosition();
            Vec3 dir{anchor.x - pos.x, anchor.y - pos.y, anchor.z - pos.z};
            float const distance = lengthOf(dir);
            if (distance < 1.2f || player.isSneaking()) return false;
            float const gain = std::min(speed, distance - 0.8f) / distance;
            if (mode == Swing) {
                // 只在绳索方向施力，保留切向速度。
                float const radial = (velocity.x * dir.x + velocity.y * dir.y + velocity.z * dir.z) / distance;
                float const force = std::clamp(speed - radial, 0.f, speed * 0.18f) / distance;
                velocity.x += dir.x * force;
                velocity.y += dir.y * force;
                velocity.z += dir.z * force;
            } else {
                velocity = Vec3{dir.x * gain, dir.y * gain, dir.z * gain};
            }
            if (resetFall) player.setFallDistance(0);
        }
        float const magnitude = lengthOf(velocity);
        if (magnitude > speed) {
            float const scale = speed / magnitude;
            velocity = Vec3{velocity.x * scale, velocity.y * scale, velocity.z * scale};
        }
        player.mBuiltInComponents->mStateVectorComponent->mPosDelta = velocity;
        return true;
    }
};

class ImpulsePacket final : public ll::network::PacketBase<ImpulsePacket> {
public:
    static constexpr std::string_view CustomPacketId{"lynx:gear_motion"};
    static constexpr uint PacketVersion{1};
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    Impulse motion;

    void write(BinaryStream& out) const override {
        auto const& m = motion;
        out.writeUnsignedVarInt(m.mode | (m.requireGliding ? 4u : 0u) | (m.resetFall ? 8u : 0u), nullptr, nullptr);
        out.writeUnsignedVarInt(m.ticks, nullptr, nullptr);
        for (float f : {m.speed, m.acceleration, m.horizontal, m.vertical, m.anchor.x, m.anchor.y, m.anchor.z})
            out.writeFloat(f, nullptr, nullptr);
    }

    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        auto flags = in.getUnsignedVarInt();
        if (!flags) return nonstd::make_unexpected(flags.error());
        auto ticks = in.getUnsignedVarInt();
        if (!ticks) return nonstd::make_unexpected(ticks.error());
        auto& m = motion;
        m.mode = *flags & 3u;
        m.requireGliding = (*flags & 4u) != 0;
        m.resetFall = (*flags & 8u) != 0;
        for (auto* v : {&m.speed, &m.acceleration, &m.horizontal, &m.vertical, &m.anchor.x, &m.anchor.y, &m.anchor.z}) {
            auto f = in.getFloat();
            if (!f) return nonstd::make_unexpected(f.error());
            if (!std::isfinite(*f)) return {};
            *v = *f;
        }
        if (m.mode <= Impulse::Swing && m.speed > 0 && m.speed <= 8) m.ticks = std::min(*ticks, 1200u);
        return {};
    }
};
} // namespace my_mod::gear
