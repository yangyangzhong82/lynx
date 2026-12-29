#pragma once

#include "Armor/ArmorSync.h"
#include "ll/api/network/packet/Packet.h"
#include "mc/deps/core/utility/BinaryStream.h"
#include <cmath>

namespace my_mod::armor {
class ArmorPacket final : public ll::network::PacketBase<ArmorPacket> {
public:
    static constexpr std::string_view CustomPacketId{"lynx:armor_attributes"};
    static constexpr uint PacketVersion{1};
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    Table entries;

    void write(BinaryStream& out) const override {
        out.writeUnsignedVarInt(static_cast<uint>(entries.size()), nullptr, nullptr);
        for (auto const& [name, values] : entries) {
            out.writeString(name, nullptr, nullptr);
            out.writeVarInt(values.toughness, nullptr, nullptr);
            out.writeFloat(values.resistance, nullptr, nullptr);
        }
    }

    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        auto count = in.getUnsignedVarInt();
        if (!count) return nonstd::make_unexpected(count.error());
        entries.clear();
        for (uint i = 0; i < *count; ++i) {
            auto name = in.getString(1024);
            if (!name) return nonstd::make_unexpected(name.error());
            auto toughness = in.getVarInt();
            if (!toughness) return nonstd::make_unexpected(toughness.error());
            auto resistance = in.getFloat();
            if (!resistance) return nonstd::make_unexpected(resistance.error());
            if (*toughness < -1 || !std::isfinite(*resistance) || *resistance > 1
                || (*resistance < 0 && *resistance != -1)) {
                return nonstd::make_unexpected(Bedrock::ErrorInfo<std::error_code>{std::make_error_code(std::errc::bad_message)});
            }
            entries.emplace(std::move(*name), Attributes{*toughness, *resistance});
        }
        return {};
    }
};
} // namespace my_mod::armor
