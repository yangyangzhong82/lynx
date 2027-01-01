#include "Armor/ArmorPacket.h"
#include "Components/Components.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientCancelJoinLevelEvent.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientStartJoinLevelEvent.h"
#include "ll/api/memory/Memory.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/world/item/Item.h"
#include <array>
#include <atomic>
#include <cstring>

namespace my_mod::armor {
namespace {
using namespace ll::literals;
using namespace ll::event;
using ll::network::PacketSide;
std::atomic<std::shared_ptr<Table const>> current;
std::array<ListenerPtr, 3> listeners;

struct Slot {
    void** address;
    void* original;
    void* replacement;
};
std::array<Slot, 2> slots{};

Attributes lookup(Item const& item) {
    if (components::hasLocalWorld()) {
        return components::readArmor(components::lookup(components::ResourceKind::Item, item.mFullName->getString()));
    }
    auto data = current.load();
    if (data) {
        auto it = data->find(item.mFullName->getString());
        if (it != data->end()) return it->second;
    }
    return {};
}

int toughness(Item const* item) {
    auto value = lookup(*item).toughness;
    return value >= 0 ? value : reinterpret_cast<int (*)(Item const*)>(slots[0].original)(item);
}

float resistance(Item const* item) {
    auto value = lookup(*item).resistance;
    return value >= 0 ? value : reinterpret_cast<float (*)(Item const*)>(slots[1].original)(item);
}

class Handler final : public ll::network::IPacketHandler {
public:
    void handle(NetworkIdentifier const&, NetEventCallback&, PacketSide, ll::network::Packet const& raw) const override {
        current.store(std::make_shared<Table const>(static_cast<ArmorPacket const&>(raw).entries));
    }
};
Handler handler;
constexpr auto packetId = ll::network::getPacketRuntimeId<ArmorPacket>;
bool active{};

// 1.26.60.05 客户端未导出 ComponentItem::$vftable，取构造函数写入的 RIP 相对表地址。
void** componentTable() {
    auto* lea = static_cast<std::byte*>(
        "48 8D 05 ?? ?? ?? ?? 48 89 07 0F B6 87 18 02 00 00 24 F1 0C 02 88 87 18 02 00 00 F3 0F 10 05 ?? ?? ?? ?? 0F 11 87 1C 02 00 00 48 8D 87 30"_sig.resolve()
    );
    if (!lea) return nullptr;
    int32_t displacement;
    std::memcpy(&displacement, lea + 3, sizeof(displacement));
    return reinterpret_cast<void**>(lea + 7 + displacement);
}
} // namespace

bool enable() {
    if (active) return true;
    auto** table = componentTable();
    auto a = ll::memory::getVtableIndex(&Item::getToughnessValue);
    auto b = ll::memory::getVtableIndex(&Item::getKnockbackResistanceValue);
    if (!table || !a || !b) return false;
    slots = {{{table + *a, table[*a], ll::memory::toFuncPtr(&toughness)},
              {table + *b, table[*b], ll::memory::toFuncPtr(&resistance)}}};
    for (auto& slot : slots) {
        ll::memory::modify(slot.address, sizeof(void*), [&] { *slot.address = slot.replacement; });
    }
    auto& bus = EventBus::getInstance();
    auto reset = [](auto const&) { current.store(nullptr); };
    listeners = {bus.emplaceListener<ClientStartJoinLevelEvent>(reset),
                 bus.emplaceListener<ClientExitLevelEvent>(reset),
                 bus.emplaceListener<ClientCancelJoinLevelEvent>(reset)};
    // 仅在原生查询已启用时声明支持，定位失败仍走服务端 Lore。
    active = ll::network::PacketRegistrar::getInstance().registerHandler(
        ArmorPacket::CustomPacketId, packetId, handler, ArmorPacket::Side);
    if (!active) disable();
    return active;
}

void disable() {
    if (!slots[0].address) return;
    if (active) ll::network::PacketRegistrar::getInstance().unregisterHandler(packetId, ArmorPacket::Side);
    active = false;
    for (auto& listener : listeners) {
        if (listener) EventBus::getInstance().removeListener(listener);
        listener.reset();
    }
    current.store(nullptr);
    for (auto& slot : slots) {
        if (*slot.address == slot.replacement) {
            ll::memory::modify(slot.address, sizeof(void*), [&] { *slot.address = slot.original; });
        }
        slot.address = nullptr;
    }
}
} // namespace my_mod::armor
