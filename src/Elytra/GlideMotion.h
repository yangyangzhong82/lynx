#pragma once

#include "Elytra/WingSettings.h"
#include "ll/api/memory/Hook.h"
#include "mc/deps/ecs/strict/StrictEntityContext.h"
#include "mc/deps/vanilla_components/AABBShapeComponent.h"
#include "mc/deps/vanilla_components/MoveRequestComponent.h"
#include "mc/entity/systems/move_collision_system/MoveCollisionSystem.h"
#include "mc/world/actor/player/Player.h"
#include <mutex>
#include <shared_mutex>

namespace my_mod::elytra::motion {
namespace {
struct Glider {
    unsigned entity;
    FlightSpeed speed;
};
// 同一进程里的 ServerPlayer 和 LocalPlayer 可能有相同的 ECS 实体编号。
std::unordered_map<AABB const*, Glider> gliders;
std::shared_mutex gliderMutex;

void reset() {
    std::unique_lock lock(gliderMutex);
    gliders.clear();
}

void track(Player const& player, FlightSpeed speed = {}) {
    auto const id = player.getEntityContext().mEntity.mRawId;
    std::unique_lock lock(gliderMutex);
    auto const* bounds = &player.getAABB();
    if (speed.horizontal == 1 && speed.descent == 1) gliders.erase(bounds);
    else gliders.insert_or_assign(bounds, Glider{id, speed});
}

using MobView = ViewT<StrictEntityContext, Include<CollidableMobFlagComponent>, AABBShapeComponent const>;
using StackView = ViewT<StrictEntityContext, AABBShapeComponent const, ActorDataFlagComponent const>;
using BlockView = ViewT<StrictEntityContext, Include<FallingBlockFlagComponent>>;
using Shapes = std::vector<BlockSourceVisitor::CollisionShape>;

// 碰撞查询只读快照，不在移动线程上查询玩家或物品。
FlightSpeed speedFor(StrictEntityContext const& entity, AABBShapeComponent const& shape) {
    std::shared_lock lock(gliderMutex);
    auto const it = gliders.find(&shape.mAABB.get());
    if (it == gliders.end() || it->second.entity != entity.mEntity->mRawId) return {};
    return it->second.speed;
}

// 只调整本次移动请求，避免把倍率写回下一刻的滑翔速度。
LL_STATIC_HOOK(
    GlideMotion, ll::memory::HookPriority::Normal, &MoveCollisionSystem::fetchCollisionShapes, void,
    StrictEntityContext const& entity, AABBShapeComponent const& shape, MaxAutoStepComponent const& step,
    Optional<CollidableMobNearFlagComponent const> nearby, MoveRequestComponent& request,
    Optional<MinecartFlagComponent const> minecart, MobView const& mobs, StackView const& stack,
    BlockView const& blocks, IConstBlockSource const& region, LocalSpatialEntityFetcher& fetcher,
    GetCollisionShapeInterface const& collision, Shapes& temp, Shapes& scratch, std::vector<AABB>& boxes
) {
    auto const speed = speedFor(entity, shape);
    if (speed.horizontal != 1 || speed.descent != 1) {
        auto scale = [&](Vec3& delta) {
            delta.x *= speed.horizontal;
            delta.z *= speed.horizontal;
            if (delta.y < 0) delta.y *= speed.descent;
        };
        scale(request.mSpeed.get());
        scale(request.mPreCollisionSpeed.get());
    }
    origin(entity, shape, step, nearby, request, minecart, mobs, stack, blocks, region, fetcher, collision, temp, scratch, boxes);
}
} // namespace
} // namespace my_mod::elytra::motion
