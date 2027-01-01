#include "Components/Elytra.h"
#include "Components/FieldGear.h"
#include "Components/Components.h"
#include "Elytra/GlideRules.h"
#include "Elytra/GlideMotion.h"
#ifdef LL_PLAT_S
#include "Elytra/WingPacket.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#else
#include "Elytra/Prediction.h"
#endif
#include "ll/api/memory/Hook.h"
#include "mc/deps/shared_types/legacy/actor/ArmorSlot.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/entity/components/MoveInputComponent.h"
#include "mc/entity/components/PlayerActionComponent.h"
#include "mc/network/packet/PlayerActionType.h"
#include "mc/server/ServerPlayer.h"
#include "mc/world/effect/MobEffectIds.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemInstance.h"
#include "mc/world/item/ItemStack.h"
#include <unordered_map>

namespace my_mod::components::elytra {
namespace {
using namespace my_mod::elytra;
#ifdef LL_PLAT_S
ll::event::ListenerPtr join;
#endif
std::unordered_map<ActorRuntimeID, unsigned> flightTicks;

std::optional<WingSettings> settingsFor(ItemStackBase const& chest) {
    if (chest.isNull() || !chest.mItem) return std::nullopt;
    auto const name = chest.getTypeName();
    if (name == "minecraft:elytra") return std::nullopt;
    auto const view = lookup(ResourceKind::Item, name);
    auto const* wing = view.find("lynx:elytra");
    if (!wing || !wing->isObject()) return std::nullopt;
    return readWing(*wing);
}

LL_STATIC_HOOK(WingEquipment, ll::memory::HookPriority::Normal, &Item::isFlyEnabled, bool, ItemInstance const& item) {
#ifdef LL_PLAT_C
    return wingSpeed(item) ? hasDurability(item) : origin(item);
#else
    return settingsFor(item) ? hasDurability(item) : origin(item);
#endif
}

LL_TYPE_INSTANCE_HOOK(WingTick, ll::memory::HookPriority::Normal, ServerPlayer, &ServerPlayer::$normalTick, void) {
    if (!isServerActor(*this)) return origin();
    // 在玩家自己的 tick 里取输入；只保留按键值，不跨原版 tick 持有组件引用。
    auto const& ctx = getEntityContext();
    auto const actions = ctx.tryGetComponent<PlayerActionComponent>();
    auto const input = ctx.tryGetComponent<MoveInputComponent>();
    bool const start = (actions && actions->mPlayerActions->test(static_cast<size_t>(PlayerActionType::StartGliding)))
        || (input && input->mRawInputState->mFlagValues->test(static_cast<size_t>(MoveInputState::Flag::JumpInputWasPressed)));
    bool const stopRequested = actions && actions->mPlayerActions->test(static_cast<size_t>(PlayerActionType::StopGliding));
    origin();
    gear::tick(*this);
    auto const id = getRuntimeID();
    auto it = flightTicks.find(id);
    if (it == flightTicks.end() && !start && !isGliding()) return;
    auto const& chest = getArmor(chestSlot);
    auto const settings = settingsFor(chest);
    if (stopRequested || !settings || !hasDurability(chest) || !canGlide(*this)) {
        if (it != flightTicks.end()) {
            if (isGliding()) stopGliding();
            motion::track(*this);
            flightTicks.erase(it);
        }
        return;
    }
    if (it == flightTicks.end()) {
        if (!isGliding()) {
            if (getFallDistance() <= 0) return;
            startGliding();
        }
        flightTicks.emplace(id, 0);
        motion::track(*this, settings->speed);
        return;
    }
    if (!isGliding()) {
        motion::track(*this);
        flightTicks.erase(it);
        return;
    }
    motion::track(*this, settings->speed);
    if (++it->second % settings->durabilityInterval != 0 || isCreative()) return;
    ItemStack worn(chest);
    auto const before = worn.getDamageValue();
    worn.hurtAndBreak(1, this);
    if (worn.getDamageValue() != before) setArmor(chestSlot, worn);
}

LL_TYPE_INSTANCE_HOOK(WingLeave, ll::memory::HookPriority::Normal, ServerPlayer, &ServerPlayer::disconnect, void) {
    gear::leave(*this);
    motion::track(*this);
    flightTicks.erase(getRuntimeID());
    origin();
}
} // namespace

bool install() {
    if (WingEquipment::hook() < 0) return false;
    if (WingTick::hook() >= 0) {
        if (WingLeave::hook() >= 0) {
#ifdef LL_PLAT_S
            join = ll::event::EventBus::getInstance().emplaceListener<ll::event::PlayerJoinEvent>([](auto& event) {
                auto& player = event.self();
                if (!WingPacket::canSendTo(player)) return;
                WingPacket packet;
                packet.speeds = elytraDefinitions();
                packet.sendTo(player);
            });
            if (join && motion::GlideMotion::hook() >= 0) return true;
            if (join) ll::event::EventBus::getInstance().removeListener(join);
            join.reset();
#else
            if (motion::GlideMotion::hook() >= 0) return true;
#endif
            WingLeave::unhook();
        }
        WingTick::unhook();
    }
    WingEquipment::unhook();
    return false;
}

#ifdef LL_PLAT_C
std::optional<my_mod::elytra::FlightSpeed> wingSpeed(ItemStackBase const& chest) {
    if (!hasLocalWorld()) return my_mod::elytra::remoteSpeed(chest);
    if (auto settings = settingsFor(chest)) return settings->speed;
    return std::nullopt;
}

void trackLocal(Player const& player, my_mod::elytra::FlightSpeed speed) { motion::track(player, speed); }
void resetMotion() { motion::reset(); }
#endif

void resetWorld() {
    motion::reset();
    flightTicks.clear();
}

void stop() {
    motion::GlideMotion::unhook();
#ifdef LL_PLAT_S
    ll::event::EventBus::getInstance().removeListener(join);
    join.reset();
#endif
    WingTick::unhook();
    WingLeave::unhook();
    WingEquipment::unhook();
    resetWorld();
}
} // namespace my_mod::components::elytra
