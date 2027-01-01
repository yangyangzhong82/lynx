#include "Fishing/Client.h"
#include "Fishing/HookPacket.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientCancelJoinLevelEvent.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientStartJoinLevelEvent.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/multiplayer/ClientLevel.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/json/Value.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/util/MolangSerializer.h"
#include "mc/util/MolangVariableMap.h"
#include "mc/world/level/ILevel.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <numbers>
#include <unordered_map>

namespace my_mod::fishing {
namespace {
std::array<ll::event::ListenerPtr, 3> listeners;
std::mutex visualMutex;
std::unordered_map<uint64, Visual> casts;
std::atomic_bool active{};

class VisualHandler final : public ll::network::IPacketHandler {
    void handle(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                ll::network::Packet const& packet) const override {
        receiveVisual(static_cast<HookPacket const&>(packet).visual);
    }
};
VisualHandler handler;

void reset() {
    std::scoped_lock lock(visualMutex);
    casts.clear();
}

// 从玩家的视线和右手位置估计竿尖，视线垂直时仍按偏航角确定右侧。
Vec3 tipOf(Actor const& actor, bool local) {
    auto eye = actor.getEyePos();
    auto look = actor.getViewVector(1.f);
    float yaw = actor.getRotation().y * std::numbers::pi_v<float> / 180.f;
    float reach = local ? 0.82f : 0.94f;
    return Vec3{eye.x + reach * look.x - 0.36f * std::cos(yaw),
                eye.y + reach * look.y - (local ? 0.16f : 0.28f),
                eye.z + reach * look.z - 0.36f * std::sin(yaw)};
}

void draw(ILevel& level, Actor& actor, bool local, Visual const& v) {
    auto end = v.pos;
    float const phase = static_cast<float>(v.lifetime);
    end.y += v.bite ? 0.12f + 0.025f * std::sin(phase * 0.26f) : -0.025f + 0.05f * std::sin(phase * 0.74f);
    level.addParticleEffect(HashedString{v.hook}, end);
    end.y += 0.21f;
    auto const tip = tipOf(actor, local);
    float sag = std::min(0.5f, 0.032f * std::hypot(tip.x - end.x, tip.z - end.z));
    auto const point = [&](float t) {
        return Vec3{std::lerp(tip.x, end.x, t), std::lerp(tip.y, end.y, t) - 4 * sag * t * (1 - t),
                    std::lerp(tip.z, end.z, t)};
    };
    auto const line = HashedString{v.line};
    // 每段只生成一块朝向相机的窄条。变量表属于这次绘制，不改玩家的动画变量。
    auto vars = MolangSerializer::deserializeVariableMap(Json::Value{Json::ValueType::ArrayValue});
    auto a = tip;
    for (int i = 1; i <= 16; ++i) {
        Vec3 const b = point(i / 16.f);
        float const len = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
        if (vars && len > 0.0001f) {
            vars->setMolangVariable(HashedString{"variable.lynx_dx"}, MolangScriptArg{(b.x - a.x) / len});
            vars->setMolangVariable(HashedString{"variable.lynx_dy"}, MolangScriptArg{(b.y - a.y) / len});
            vars->setMolangVariable(HashedString{"variable.lynx_dz"}, MolangScriptArg{(b.z - a.z) / len});
            vars->setMolangVariable(HashedString{"variable.lynx_half"}, MolangScriptArg{len * 0.51f});
            auto mid = Vec3{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
            level.addParticleEffect(line, mid, *vars);
        } else if (!vars) {
            int n = std::clamp(int(std::ceil(len / 0.075f)), 1, 16);
            for (int j = 0; j < n; ++j)
                level.addParticleEffect(HashedString{"lynx:silk_point"}, point((i - 1 + float(j) / n) / 16.f));
        }
        a = b;
    }
}
} // namespace

bool receiveVisual(Visual const& visual) {
    if (!active) return false;
    std::scoped_lock lock(visualMutex);
    if (!visual.lifetime) casts.erase(visual.owner);
    else casts.insert_or_assign(visual.owner, visual);
    return true;
}

void tick(LocalPlayer& player) {
    std::vector<Visual> frame;
    {
        std::scoped_lock lock(visualMutex);
        if (casts.empty()) return;
        for (auto& [id, v] : casts) {
            frame.push_back(v);
            if (v.bite) --v.bite;
            --v.lifetime;
        }
        std::erase_if(casts, [](auto const& entry) { return !entry.second.lifetime; });
    }
    auto* level = player.mClient.getLevel();
    if (!level) return;
    for (auto const& v : frame) {
        if (v.dimension != player.getDimensionId().mValue) continue;
        bool const local = v.owner == player.getRuntimeID().rawID;
        Actor* actor = local ? static_cast<Actor*>(&player) : level->getRuntimeEntity(ActorRuntimeID{v.owner}, false);
        if (!actor || !actor->isPlayer() || !actor->isAlive() || actor->distanceToSqr(v.pos) > 100.f * 100.f) continue;
        draw(*level, *actor, local, v);
    }
}

bool enable() {
    if (active) return true;
    if (!ll::network::PacketRegistrar::getInstance().registerHandler(HookPacket::CustomPacketId,
        ll::network::getPacketRuntimeId<HookPacket>, handler, HookPacket::Side)) return false;
    using namespace ll::event;
    auto& bus = EventBus::getInstance();
    auto clear = [](auto const&) { reset(); };
    listeners = {bus.emplaceListener<ClientStartJoinLevelEvent>(clear), bus.emplaceListener<ClientExitLevelEvent>(clear),
                 bus.emplaceListener<ClientCancelJoinLevelEvent>(clear)};
    active = true;
    return true;
}

void disable() {
    if (!active) return;
    ll::network::PacketRegistrar::getInstance().unregisterHandler(ll::network::getPacketRuntimeId<HookPacket>, HookPacket::Side);
    for (auto& listener : listeners) {
        ll::event::EventBus::getInstance().removeListener(listener);
        listener.reset();
    }
    reset();
    active = false;
}
} // namespace my_mod::fishing
