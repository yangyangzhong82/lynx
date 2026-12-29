#include "Elytra/Prediction.h"
#include "Elytra/GlideRules.h"
#include "Elytra/GlideMotion.h"
#include "Elytra/WingPacket.h"
#include "Elytra/Impulse.h"
#include "Fishing/Client.h"
#include <mutex>
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientCancelJoinLevelEvent.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientStartJoinLevelEvent.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/entity/components/MoveInputComponent.h"
#include "mc/world/item/ItemInstance.h"
#include <array>
#include <atomic>

namespace my_mod::elytra {
namespace {
std::atomic<std::shared_ptr<SpeedTable const>> speeds;
std::array<ll::event::ListenerPtr, 3> listeners;
bool active{};

class Handler final : public ll::network::IPacketHandler {
    void handle(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                ll::network::Packet const& packet) const override {
        speeds.store(std::make_shared<SpeedTable const>(static_cast<WingPacket const&>(packet).speeds));
    }
};
Handler handler;

using gear::ImpulsePacket;
std::mutex impulseMutex;
gear::Impulse impulse;

class ImpulseHandler final : public ll::network::IPacketHandler {
    void handle(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                ll::network::Packet const& packet) const override {
        std::scoped_lock lock(impulseMutex);
        impulse = static_cast<ImpulsePacket const&>(packet).motion;
    }
};
ImpulseHandler impulseHandler;

bool customWing(ItemStackBase const& chest) {
    auto table = speeds.load();
    return table && !table->empty() && !chest.isNull() && table->contains(chest.getTypeName());
}

LL_STATIC_HOOK(WingEquipment, ll::memory::HookPriority::Normal, &Item::isFlyEnabled, bool, ItemInstance const& item) {
    return customWing(item) ? hasDurability(item) : origin(item);
}

bool ready(Player& player, ItemStack const& chest) {
    return hasDurability(chest) && canGlide(player) && player.getFallDistance() > 0;
}

LL_TYPE_INSTANCE_HOOK(TryGlide, ll::memory::HookPriority::Normal, Player, &Player::tryStartGliding, bool) {
    if (!isLocalPlayer()) return origin();
    auto const& chest = getArmor(chestSlot);
    if (!customWing(chest)) return origin();
    if (isGliding() || !ready(*this, chest)) return false;
    startGliding();
    return true;
}

LL_TYPE_INSTANCE_HOOK(LocalTick, ll::memory::HookPriority::Normal, LocalPlayer, &LocalPlayer::$normalTick, void) {
    auto const& chest = getArmor(chestSlot);
    if (customWing(chest)) {
        if (isGliding()) {
            if (!hasDurability(chest) || !canGlide(*this)) stopGliding();
        } else {
            // 自定义胸甲可能在客户端生成原版滑翔意图之前被过滤。
            auto input = getEntityContext().tryGetComponent<MoveInputComponent>();
            if (input && input->mRawInputState->mFlagValues->test(static_cast<size_t>(MoveInputState::Flag::JumpInputWasPressed))
                && ready(*this, chest)) startGliding();
        }
    }
    origin();
    fishing::tick(*this);
    {
        std::scoped_lock lock(impulseMutex);
        if (impulse.ticks && !impulse.advance(*this)) impulse = {};
    }
    if (isGliding()) {
        auto table = speeds.load();
        auto const& equipped = getArmor(chestSlot);
        if (table && !equipped.isNull()) {
            auto it = table->find(equipped.getTypeName());
            if (it != table->end() && hasDurability(equipped)) {
                motion::track(*this, it->second);
                return;
            }
        }
    }
    motion::track(*this);
}
} // namespace

bool enablePrediction() {
    if (active) return true;
    if (WingEquipment::hook() < 0) return false;
    if (TryGlide::hook() < 0) {
        WingEquipment::unhook();
        return false;
    }
    if (LocalTick::hook() < 0) {
        TryGlide::unhook();
        WingEquipment::unhook();
        return false;
    }
    if (motion::GlideMotion::hook() < 0) {
        LocalTick::unhook();
        TryGlide::unhook();
        WingEquipment::unhook();
        return false;
    }
    if (!ll::network::PacketRegistrar::getInstance().registerHandler(WingPacket::CustomPacketId,
            ll::network::getPacketRuntimeId<WingPacket>, handler, WingPacket::Side)) {
        motion::GlideMotion::unhook();
        LocalTick::unhook();
        TryGlide::unhook();
        WingEquipment::unhook();
        return false;
    }
    if (!ll::network::PacketRegistrar::getInstance().registerHandler(ImpulsePacket::CustomPacketId,
            ll::network::getPacketRuntimeId<ImpulsePacket>, impulseHandler, ImpulsePacket::Side)) {
        ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<WingPacket>, WingPacket::Side);
        motion::GlideMotion::unhook();
        LocalTick::unhook();
        TryGlide::unhook();
        WingEquipment::unhook();
        return false;
    }
    using namespace ll::event;
    auto& bus = EventBus::getInstance();
    auto reset = [](auto const&) {
        speeds.store(nullptr);
        motion::reset();
        std::scoped_lock lock(impulseMutex);
        impulse = {};
    };
    listeners = {bus.emplaceListener<ClientStartJoinLevelEvent>(reset), bus.emplaceListener<ClientExitLevelEvent>(reset),
                 bus.emplaceListener<ClientCancelJoinLevelEvent>(reset)};
    active = true;
    return true;
}

void disablePrediction() {
    if (!active) return;
    ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<ImpulsePacket>, ImpulsePacket::Side);
    {
        std::scoped_lock lock(impulseMutex);
        impulse = {};
    }
    ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<WingPacket>, WingPacket::Side);
    for (auto& listener : listeners) {
        ll::event::EventBus::getInstance().removeListener(listener);
        listener.reset();
    }
    LocalTick::unhook();
    TryGlide::unhook();
    WingEquipment::unhook();
    motion::GlideMotion::unhook();
    motion::reset();
    speeds.store(nullptr);
    active = false;
}
} // namespace my_mod::elytra
