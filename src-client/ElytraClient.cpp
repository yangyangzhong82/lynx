#include "Elytra/Prediction.h"
#include "Elytra/GlideRules.h"
#include "Components/Elytra.h"
#include "Elytra/WingPacket.h"
#include "Elytra/Impulse.h"
#include "Components/Components.h"
#include "Fishing/Client.h"
#include <mutex>
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientCancelJoinLevelEvent.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientStartJoinLevelEvent.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/entity/components/MoveInputComponent.h"
#include "mc/entity/components/ReplayStateComponent.h"
#include "mc/entity/components/ServerPlayerCurrentMovementComponent.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/network/packet/PlayerInputTick.h"
#include <array>
#include <atomic>

namespace my_mod::elytra {
namespace {
std::atomic<std::shared_ptr<SpeedTable const>> speeds;
std::array<ll::event::ListenerPtr, 3> listeners;
std::atomic_bool active{};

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

uint64 inputTick(Player& player, bool local) {
    auto const& ctx = player.getEntityContext();
    if (local) {
        if (auto replay = ctx.tryGetComponent<ReplayStateComponent>()) return replay->mCurrentTick;
    } else if (auto movement = ctx.tryGetComponent<ServerPlayerCurrentMovementComponent>()) {
        return movement->mCurrentUpdate->mClientTick->mValue;
    }
    return PlayerInputTick{ctx}.mValue;
}

// 本地玩家用当前视角产生推进帧，内置服务端只消费已经产生的帧。
struct HostBoost {
    struct Frame {
        uint64 tick{};
        Vec3 velocity{0, 0, 0};
    };
    std::array<Frame, 32> frames{};
    ActorRuntimeID owner;
    int dimension{};
    gear::Impulse boost;
    uint64 ignition{}, last{}, localTick{}, serverTick{};
    bool useInput{};

    void start(Player& player, gear::Impulse const& motion, uint64 client, uint64 server) {
        // 连续点火只续时，保留原来的输入编号、起步进度和未消费的速度。
        if (!last || owner != player.getRuntimeID() || dimension != player.getDimensionId().mValue) {
            *this = {};
            owner = player.getRuntimeID();
            dimension = player.getDimensionId().mValue;
            auto const latest = std::max(client, server);
            useInput = client && server && latest - std::min(client, server) < frames.size();
            if (useInput) localTick = serverTick = latest;
        }
        boost = motion;
        last = localTick + motion.ticks;
    }

    bool valid(Player& player) const {
        return player.getRuntimeID() == owner && player.getDimensionId().mValue == dimension && player.isAlive()
            && !player.isSpectator() && !player.getVehicle() && (!boost.requireGliding || player.isGliding());
    }

    bool restore(Player& player, uint64 tick) const {
        auto const& frame = frames[tick % frames.size()];
        if (!tick || frame.tick != tick) return false;
        player.mBuiltInComponents->mStateVectorComponent->mPosDelta = frame.velocity;
        return true;
    }

    void predict(Player& player, uint64 input) {
        if (!valid(player)) {
            last = 0;
            return;
        }
        auto const tick = useInput && input ? input : localTick + 1;
        // 重放同一输入时恢复速度，不再加速一次，也不扣推进时长。
        if (tick <= localTick) {
            restore(player, tick);
            return;
        }
        if (localTick >= last) return;
        if (!ignition) {
            // 以真正收到的第一帧为准，跳过点火前的空档，不向过去插值。
            ignition = tick;
            localTick = serverTick = tick - 1;
            last = localTick + boost.ticks;
        }
        auto const end = std::min(tick, last);
        auto const& previous = frames[localTick % frames.size()];
        Vec3 const before = localTick && previous.tick == localTick ? previous.velocity : player.getPosDelta();
        auto step = boost;
        // 前四刻逐步增加推力。短时火箭最迟在最后一刻达到配置的加速度。
        auto const ramp = std::min(4u, boost.ticks);
        auto const elapsed = end - ignition + 1;
        if (elapsed < ramp) step.acceleration *= static_cast<float>(elapsed) / static_cast<float>(ramp);
        if (!step.advance(player)) {
            last = 0;
            return;
        }
        auto const& velocity = player.getPosDelta();
        // 本地跳刻时只补齐缓存里的中间速度，不给玩家额外施加推力。
        auto const count = std::min<uint64>(end - localTick, frames.size());
        for (uint64 i = end - count + 1; i < end; ++i) {
            float const t = static_cast<float>(i - localTick) / static_cast<float>(end - localTick);
            frames[i % frames.size()] = {i, Vec3{std::lerp(before.x, velocity.x, t), std::lerp(before.y, velocity.y, t),
                                               std::lerp(before.z, velocity.z, t)}};
        }
        frames[end % frames.size()] = {end, velocity};
        localTick = end;
    }

    bool consume(Player& player, uint64 input) {
        if (!valid(player)) {
            last = 0;
            return false;
        }
        auto const requested = useInput && input ? input : serverTick + 1;
        if (!ignition || requested < ignition) return false;
        if (requested <= serverTick) {
            restore(player, requested);
            return false;
        }
        // 内置服务端跑在本地玩家前面时，不能提前占用下一次转向的输入刻。
        auto const tick = std::min(requested, localTick);
        if (tick <= serverTick) return false;
        serverTick = tick;
        return restore(player, tick);
    }
};
HostBoost hostBoost;
uint64 lastLocalInput{};

void resetImpulse() {
    std::scoped_lock lock(impulseMutex);
    impulse = {};
    hostBoost = {};
    lastLocalInput = 0;
}

class ImpulseHandler final : public ll::network::IPacketHandler {
    void handle(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                ll::network::Packet const& packet) const override {
        if (!active) return;
        std::scoped_lock lock(impulseMutex);
        impulse = static_cast<ImpulsePacket const&>(packet).motion;
    }
};
ImpulseHandler impulseHandler;

using components::elytra::wingSpeed;

bool ready(Player& player, ItemStack const& chest) {
    return hasDurability(chest) && canGlide(player) && player.getFallDistance() > 0;
}

LL_TYPE_INSTANCE_HOOK(TryGlide, ll::memory::HookPriority::Normal, Player, &Player::tryStartGliding, bool) {
    if (!isLocalPlayer()) return origin();
    auto const& chest = getArmor(chestSlot);
    if (!wingSpeed(chest)) return origin();
    if (isGliding() || !ready(*this, chest)) return false;
    startGliding();
    return true;
}

LL_TYPE_INSTANCE_HOOK(LocalTick, ll::memory::HookPriority::Normal, LocalPlayer, &LocalPlayer::$normalTick, void) {
    auto const& chest = getArmor(chestSlot);
    if (wingSpeed(chest)) {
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
        if (components::hasLocalWorld()) {
            lastLocalInput = inputTick(*this, true);
            if (hostBoost.last && getRuntimeID() == hostBoost.owner) hostBoost.predict(*this, lastLocalInput);
        }
        if (impulse.ticks && !impulse.advance(*this)) impulse = {};
    }
    if (isGliding()) {
        auto const& equipped = getArmor(chestSlot);
        if (auto speed = wingSpeed(equipped); speed && hasDurability(equipped)) {
            components::elytra::trackLocal(*this, *speed);
            return;
        }
    }
    components::elytra::trackLocal(*this);
}
} // namespace

std::optional<FlightSpeed> remoteSpeed(ItemStackBase const& chest) {
    auto table = speeds.load();
    if (!table || table->empty() || chest.isNull()) return std::nullopt;
    auto it = table->find(chest.getTypeName());
    if (it == table->end()) return std::nullopt;
    return it->second;
}

bool receiveHostImpulse(Player& player, gear::Impulse const& motion) {
    if (!active) return false;
    std::scoped_lock lock(impulseMutex);
    if (motion.mode == gear::Impulse::Boost && motion.ticks) {
        impulse = {};
        hostBoost.start(player, motion, lastLocalInput, inputTick(player, false));
    } else {
        hostBoost = {};
        impulse = motion;
    }
    return true;
}

bool advanceHostBoost(Player& player, gear::Impulse& motion) {
    std::scoped_lock lock(impulseMutex);
    bool const applied = hostBoost.last && hostBoost.consume(player, inputTick(player, false));
    if (hostBoost.serverTick >= hostBoost.last) {
        motion.ticks = 0;
        hostBoost.last = 0;
    }
    return applied;
}

bool enablePrediction() {
    if (active) return true;
    if (TryGlide::hook() < 0) return false;
    if (LocalTick::hook() < 0) {
        TryGlide::unhook();
        return false;
    }
    if (!ll::network::PacketRegistrar::getInstance().registerHandler(WingPacket::CustomPacketId,
            ll::network::getPacketRuntimeId<WingPacket>, handler, WingPacket::Side)) {
        LocalTick::unhook();
        TryGlide::unhook();
        return false;
    }
    if (!ll::network::PacketRegistrar::getInstance().registerHandler(ImpulsePacket::CustomPacketId,
            ll::network::getPacketRuntimeId<ImpulsePacket>, impulseHandler, ImpulsePacket::Side)) {
        ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<WingPacket>, WingPacket::Side);
        LocalTick::unhook();
        TryGlide::unhook();
        return false;
    }
    using namespace ll::event;
    auto& bus = EventBus::getInstance();
    auto reset = [](auto const&) {
        speeds.store(nullptr);
        components::elytra::resetMotion();
        resetImpulse();
    };
    listeners = {bus.emplaceListener<ClientStartJoinLevelEvent>(reset), bus.emplaceListener<ClientExitLevelEvent>(reset),
                 bus.emplaceListener<ClientCancelJoinLevelEvent>(reset)};
    active = true;
    return true;
}

void disablePrediction() {
    if (!active) return;
    ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<ImpulsePacket>, ImpulsePacket::Side);
    resetImpulse();
    ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<WingPacket>, WingPacket::Side);
    for (auto& listener : listeners) {
        ll::event::EventBus::getInstance().removeListener(listener);
        listener.reset();
    }
    LocalTick::unhook();
    TryGlide::unhook();
    components::elytra::resetMotion();
    speeds.store(nullptr);
    active = false;
}
} // namespace my_mod::elytra
