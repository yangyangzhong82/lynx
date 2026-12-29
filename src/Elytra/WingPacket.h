#pragma once

#include "Elytra/WingSettings.h"
#include "ll/api/network/packet/Packet.h"
#include "mc/deps/core/utility/BinaryStream.h"

namespace my_mod::elytra {

class WingPacket final : public ll::network::PacketBase<WingPacket> {
public:
    static constexpr std::string_view CustomPacketId{"lynx:elytra_items"};
    static constexpr uint PacketVersion{2};
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    SpeedTable speeds;

    void write(BinaryStream& out) const override {
        out.writeUnsignedVarInt(static_cast<uint>(speeds.size()), nullptr, nullptr);
        for (auto const& [id, speed] : speeds) {
            out.writeString(id, nullptr, nullptr);
            out.writeFloat(speed.horizontal, nullptr, nullptr);
            out.writeFloat(speed.descent, nullptr, nullptr);
        }
    }

    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        auto count = in.getUnsignedVarInt();
        if (!count) return nonstd::make_unexpected(count.error());
        speeds.clear();
        for (uint i = 0; i < *count; ++i) {
            auto id = in.getString(1024);
            if (!id) return nonstd::make_unexpected(id.error());
            auto horizontal = in.getFloat();
            if (!horizontal) return nonstd::make_unexpected(horizontal.error());
            auto descent = in.getFloat();
            if (!descent) return nonstd::make_unexpected(descent.error());
            speeds.emplace(std::move(*id), FlightSpeed{multiplier(*horizontal), multiplier(*descent)});
        }
        return {};
    }
};
}
