#include "Armor/ArmorPacket.h"
#include "Components/Components.h"
#include "mod/Global.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/memory/Hook.h"
#include "mc/deps/cereal/ReflectionCtx.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/NetworkSystem.h"
#include "mc/network/packet/CreativeGroupInfoPayload.h"
#include "mc/network/packet/CreativeItemEntryPayload.h"
#include "mc/network/packet/CreativeContentPacket.h"
#include "mc/network/packet/InventoryContentPacket.h"
#include "mc/network/packet/InventorySlotPacket.h"
#include "mc/util/StringByteInput.h"
#include "mc/world/item/Item.h"
#include <algorithm>

namespace my_mod::armor {
namespace {
ll::event::ListenerPtr join;

// 物品用户数据以 short 0（无 NBT）或 short -1、版本 1、LE NBT 开头。
// 只替换这一段，后面的可放置/破坏列表和其他附加数据原样保留。
bool appendLore(std::string& buffer, Attributes values) {
    if (buffer.size() < 2) return false;
    CompoundTag root;
    size_t end = 2;
    if (buffer.starts_with(std::string_view("\xff\xff\x01\x0a\0\0", 6))) {
        StringByteInput input(buffer, 6);
        if (!root.load(input)) return false;
        end = input.mIdx;
    } else if (buffer[0] || buffer[1]) {
        return false;
    }
    if (!root.contains("display")) root["display"] = CompoundTag{};
    if (!root.contains("display", Tag::Compound)) return false;
    auto& display = root["display"].get<CompoundTag>();
    if (!display.contains("Lore")) display["Lore"] = ListTag{};
    if (!display.contains("Lore", Tag::List)) return false;
    auto& lore = display["Lore"].get<ListTag>();
    if (!lore.empty() && lore.mType != Tag::String) return false;
    auto append = [&](std::string line) {
        if (std::none_of(lore.begin(), lore.end(), [&](auto const& entry) {
                return static_cast<std::string const&>(static_cast<StringTag const&>(*entry.get())) == line;
            })) lore.add(std::make_unique<StringTag>(std::move(line)));
    };
    if (values.toughness > 0) append(tr("armor.toughness", values.toughness));
    if (values.resistance > 0) append(tr("armor.resistance", static_cast<int>(values.resistance * 10)));
    buffer.replace(0, end, std::string("\xff\xff\x01", 3) + root.toBinaryNbt());
    return true;
}

template <class PacketType, class Visit>
bool visitItems(PacketType& packet, Visit visit) {
    switch (packet.getId()) {
    case MinecraftPacketIds::InventoryContent: {
        auto& content = static_cast<std::conditional_t<std::is_const_v<PacketType>, InventoryContentPacket const, InventoryContentPacket>&>(packet);
        for (auto& item : *content.mSlots) if (visit(item)) return true;
        break;
    }
    case MinecraftPacketIds::InventorySlot: {
        auto& slot = static_cast<std::conditional_t<std::is_const_v<PacketType>, InventorySlotPacket const, InventorySlotPacket>&>(packet);
        return visit(*slot.mItem);
    }
    case MinecraftPacketIds::CreativeContent: {
        auto& creative = static_cast<std::conditional_t<std::is_const_v<PacketType>, CreativeContentPacket const, CreativeContentPacket>&>(packet);
        for (auto& entry : *creative.mEntries) if (visit(*entry.mItemDescriptor)) return true;
        for (auto& group : *creative.mGroups) if (visit(*group.mIcon)) return true;
        break;
    }
    default: break;
    }
    return false;
}

// 在发给单个连接时才决定是否装饰，避免多个玩家共用的原包携带 Lore。
LL_TYPE_INSTANCE_HOOK(
    SendItems, ll::memory::HookPriority::Normal, NetworkSystem, &NetworkSystem::send,
    void, NetworkIdentifier const& id, Packet const& packet, SubClientId subId
) {
    auto const type = packet.getId();
    if ((type != MinecraftPacketIds::InventoryContent && type != MinecraftPacketIds::InventorySlot
         && type != MinecraftPacketIds::CreativeContent) || ArmorPacket::canSendTo(id)) {
        return origin(id, packet, subId);
    }
    auto attributes = [](auto const& descriptor) -> Attributes {
        if (!descriptor.mImpl) return {};
        auto* item = descriptor.getItem();
        if (!item) return {};
        return components::readArmor(components::lookup(components::ResourceKind::Item, item->mFullName->getString()));
    };
    if (!visitItems(packet, [&](auto const& item) {
            auto values = attributes(item);
            return values.toughness > 0 || values.resistance > 0;
        })) return origin(id, packet, subId);

    // 由原版序列化器复制完整负载，包括 NetId、容器信息和创造栏分组。
    auto copy = MinecraftPackets::createPacket(type);
    if (!copy) return origin(id, packet, subId);
    copy->mPriority = packet.mPriority;
    copy->mReliability = packet.mReliability;
    copy->mSenderSubId = packet.mSenderSubId;
    copy->mCompressible = packet.mCompressible;
    copy->setSerializationMode(packet.getSerializationMode());
    BinaryStream stream;
    auto const& ctx = *mReflectionCtx;
    packet.write(stream, ctx);
    ReadOnlyBinaryStream input(stream.mBuffer, false);
    if (!copy->read(input, ctx) || !input.ensureReadCompleted()) return origin(id, packet, subId);
    bool changed = false;
    visitItems(*copy, [&](auto& item) {
        auto values = attributes(item);
        if (values.toughness > 0 || values.resistance > 0) changed |= appendLore(*item.mUserDataBuffer, values);
        return false;
    });
    origin(id, changed ? *copy : packet, subId);
}
} // namespace

bool enable() {
    if (join) return true;
    if (SendItems::hook() < 0) return false;
    join = ll::event::EventBus::getInstance().emplaceListener<ll::event::PlayerJoinEvent>([](auto& event) {
        auto& player = event.self();
        if (!ArmorPacket::canSendTo(player)) return;
        ArmorPacket packet;
        packet.entries = components::armorDefinitions();
        packet.sendTo(player);
    });
    if (!join) SendItems::unhook();
    return !!join;
}

void disable() {
    if (!join) return;
    ll::event::EventBus::getInstance().removeListener(join);
    join.reset();
    SendItems::unhook();
}
} // namespace my_mod::armor
