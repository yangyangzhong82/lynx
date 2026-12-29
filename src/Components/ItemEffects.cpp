#include "Components/ItemEffects.h"

#include "mc/deps/json/Value.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/packet/AnimateEntityPacket.h"
#include "mc/network/packet/PlaySoundPacket.h"
#include "mc/network/packet/SpawnParticleEffectPacket.h"
#include "mc/world/actor/Actor.h"
#include <algorithm>

namespace my_mod::components::item_effects {
namespace {

std::string resourceId(Json::Value const& entry) {
    if (entry.isString()) return entry.asString("");
    if (entry.isObject() && entry["id"].isString()) return entry["id"].asString("");
    return {};
}

float number(Json::Value const& entry, char const* key, float fallback) {
    if (!entry.isObject() || !entry[key].isNumeric()) return fallback;
    return std::max(0.0f, static_cast<float>(entry[key].asDouble(fallback)));
}

} // namespace

void playAnimation(Actor& actor, Json::Value const& animation, char const* controller) {
    auto id = resourceId(animation);
    if (id.empty()) return;
    // 通过原版工厂构造 /playanimation 的数据包，无需调用未导出的载荷构造函数。
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::TriggerAnimation);
    auto& data = static_cast<AnimateEntityPacket&>(*packet);
    data.mRuntimeIds->push_back(actor.getRuntimeID());
    data.mAnimation = std::move(id);
    data.mNextState = "default";
    data.mController = controller;
    data.mBlendOutTime = number(animation, "blend_out_time", 0.15f);
    data.mStopExpressionVersion = MolangVersion::Latest;
    data.mStopExpression = animation.isObject() && animation["stop_expression"].isString()
                             ? animation["stop_expression"].asString("")
                             : "query.any_animation_finished";
    packet->sendTo(actor.getFeetBlockPos(), actor.getDimensionId());
}

void spawnParticles(Actor& actor, Json::Value const& particles) {
    if (!particles.isArray()) return;
    auto const feet = actor.getFeetPos();
    auto const dimension = actor.getDimensionId();
    for (unsigned i = 0; i < particles.size(); ++i) {
        auto const& entry = particles[i];
        auto id = resourceId(entry);
        if (id.empty()) continue;
        auto pos = feet;
        if (entry.isObject()) {
            auto const& offset = entry["offset"];
            if (offset.isArray() && offset.size() == 3) {
                pos.x += static_cast<float>(offset[0].asDouble(0));
                pos.y += static_cast<float>(offset[1].asDouble(0));
                pos.z += static_cast<float>(offset[2].asDouble(0));
            }
        }
        auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::SpawnParticleEffect);
        auto& data = static_cast<SpawnParticleEffectPacket&>(*packet);
        data.mVanillaDimensionId = static_cast<unsigned char>(dimension.mValue);
        data.mActorId = ActorUniqueID::INVALID_ID();
        data.mPos = pos;
        data.mEffectName = std::move(id);
        packet->sendTo(actor.getFeetBlockPos(), dimension);
    }
}

void playSound(Actor& actor, Json::Value const& sound) {
    auto id = resourceId(sound);
    if (id.empty()) return;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::PlaySound);
    auto& data = static_cast<PlaySoundPacket&>(*packet);
    data.mName = std::move(id);
    // PlaySoundPacket 使用 1/8 格为单位的定点坐标。
    auto const& pos = actor.getPosition();
    data.mPos = BlockPos{int(pos.x * 8), int(pos.y * 8), int(pos.z * 8)};
    data.mVolume = number(sound, "volume", 1);
    data.mPitch = number(sound, "pitch", 1);
    data.mLoopCount = 0;
    data.mBypassListenerRangeCheck = false;
    packet->sendTo(actor.getFeetBlockPos(), actor.getDimensionId());
}

} // namespace my_mod::components::item_effects
