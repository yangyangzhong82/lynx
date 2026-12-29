#pragma once

#include "ll/api/network/packet/Packet.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/core/utility/BinaryStream.h"
#include <cmath>

namespace my_mod::fishing {
struct Visual {
    uint64 owner{};
    int dimension{};
    unsigned lifetime{};
    unsigned bite{};
    Vec3 pos{0, 0, 0};
    std::string hook;
    std::string line;
};

class HookPacket final : public ll::network::PacketBase<HookPacket> {
public:
    static constexpr std::string_view CustomPacketId{"lynx:fishing_visual"};
    static constexpr uint PacketVersion{1};
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    Visual visual;

    void write(BinaryStream& out) const override {
        out.writeUnsignedVarInt64(visual.owner, nullptr, nullptr);
        out.writeUnsignedVarInt(visual.lifetime, nullptr, nullptr);
        if (!visual.lifetime) return;
        out.writeVarInt(visual.dimension, nullptr, nullptr);
        out.writeUnsignedVarInt(visual.bite, nullptr, nullptr);
        for (auto v : {visual.pos.x, visual.pos.y, visual.pos.z}) out.writeFloat(v, nullptr, nullptr);
        out.writeString(visual.hook, nullptr, nullptr);
        out.writeString(visual.line, nullptr, nullptr);
    }

    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        auto id = in.getUnsignedVarInt64();
        if (!id) return nonstd::make_unexpected(id.error());
        auto ticks = in.getUnsignedVarInt();
        if (!ticks) return nonstd::make_unexpected(ticks.error());
        visual = Visual{*id};
        if (!*ticks || *ticks > 144000) return {};
        auto dim = in.getVarInt();
        if (!dim) return nonstd::make_unexpected(dim.error());
        auto bite = in.getUnsignedVarInt();
        if (!bite) return nonstd::make_unexpected(bite.error());
        for (auto* v : {&visual.pos.x, &visual.pos.y, &visual.pos.z}) {
            auto value = in.getFloat();
            if (!value) return nonstd::make_unexpected(value.error());
            if (!std::isfinite(*value)) return {};
            *v = *value;
        }
        auto hook = in.getString(128);
        if (!hook) return nonstd::make_unexpected(hook.error());
        auto line = in.getString(128);
        if (!line) return nonstd::make_unexpected(line.error());
        visual.dimension = *dim;
        visual.lifetime = *ticks;
        visual.bite = *bite;
        visual.hook = std::move(*hook);
        visual.line = std::move(*line);
        return {};
    }
};
} // namespace my_mod::fishing
