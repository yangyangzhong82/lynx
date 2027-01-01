#include "Components/FieldGear.h"
#include "Components/Components.h"
#include "Components/ItemEffects.h"
#include "Elytra/Impulse.h"
#include "Fishing/HookPacket.h"
#ifdef LL_PLAT_C
#include "Elytra/Prediction.h"
#include "Fishing/Client.h"
#endif
#include "mod/Global.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/memory/Hook.h"
#include "mc/deps/shared_types/legacy/actor/ArmorSlot.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/packet/AddActorPacket.h"
#include "mc/network/packet/MoveActorAbsolutePacket.h"
#include "mc/network/packet/RemoveActorPacket.h"
#include "mc/network/packet/SetActorMotionPacket.h"
#include "mc/network/packet/SpawnParticleEffectPacket.h"
#include "mc/util/LootTableUtils.h"
#include "mc/world/actor/item/ItemActor.h"
#include "mc/world/actor/DataItem.h"
#include "mc/world/attribute/AttributeInstance.h"
#include "mc/world/attribute/AttributeInstanceConstRef.h"
#include "mc/world/attribute/SharedAttributes.h"
#include "mc/world/gamemode/GameMode.h"
#include "mc/world/gamemode/InteractionResult.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/components/ComponentItem.h"
#include "mc/world/item/enchanting/EnchantUtils.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/Spawner.h"
#include "mc/world/level/Tick.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/storage/loot/LootTables.h"
#include "mc/world/phys/HitResult.h"
#include <random>
#include <unordered_map>

namespace my_mod::components::gear {
namespace {
using my_mod::gear::Impulse;
using my_mod::gear::ImpulsePacket;
using Slot = SharedTypes::Legacy::ArmorSlot;
using Config = Json::Value const&;

float number(Config c, char const* key, float fallback, float low, float high) {
    auto const& field = c[key];
    if (!field.isNumeric()) return fallback;
    float const value = static_cast<float>(field.asDouble(fallback));
    return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
}

int count(Config c, char const* key, int fallback, int low = 0, int high = 72000) {
    return c[key].isInt() ? std::clamp(c[key].asInt(fallback), low, high) : fallback;
}

bool flag(Config c, char const* key, bool fallback) {
    return c[key].isBool() ? c[key].asBool(fallback) : fallback;
}

bool contains(Config list, std::string const& id) {
    if (!list.isArray()) return false;
    for (uint i = 0; i < list.size(); ++i)
        if (list[i].isString() && list[i].asString("") == id) return true;
    return false;
}

bool disguised(Actor const& mob, Actor const& player) {
    if (!isServerActor(mob) || !player.isPlayer() || mob.isPlayer() || !mob.hasCategory(ActorCategory::Mob)) return false;
    auto const& mask = player.getArmor(Slot::Head);
    if (mask.isNull()) return false;
    auto const fields = lookup(ResourceKind::Item, mask.getTypeName());
    auto const* c = fields.find("lynx:disguise");
    if (!c || !c->isObject() || !contains((*c)["ignore_targets"], mob.getTypeName())) return false;
    // 只让受击的生物识破攻击者，沿用原版记录的仇恨时间。
    if (flag(*c, "break_on_attack", true) && mob.mLastHurtByPlayerTime > 0
        && mob.mLastHurtByPlayerId.get() == player.getOrCreateUniqueID()) return false;
    auto const scale = number(*c, "detection_range_multiplier", 0, 0, 1);
    if (scale == 0) return true;
    if (scale == 1) return false;
    auto const range = mob.getAttribute(SharedAttributes::FOLLOW_RANGE());
    float const radius = scale * (range.mPtr ? range.mPtr->mCurrentValue : 16.f);
    return mob.distanceToSqr(player) > radius * radius;
}

LL_TYPE_INSTANCE_HOOK(GearAttack, ll::memory::HookPriority::Normal, Actor, &Actor::canAttack, bool, Actor const& other) {
    return origin(other) && !disguised(*this, other);
}

LL_TYPE_INSTANCE_HOOK(GearTarget, ll::memory::HookPriority::Normal, Mob, &Mob::$setTarget, void, Actor* other) {
    if (other && disguised(*this, *other)) return;
    origin(other);
}

enum class HookPhase { Flying, Grounded, Floating };

struct Cast {
    std::string rod;
    int slot;
    float range;
    Vec3 pos;
    Vec3 velocity;
    int waitTicks;
    int windowTicks;
    uint64 end;
    std::string castParticle;
    std::string waitParticle;
    std::string biteParticle;
    std::string hookEffect;
    std::string lineEffect;
    ActorUniqueID hookId;
    ActorRuntimeID runtimeId;
    DimensionType dimension;
    uint64 owner;
    HookPhase phase{HookPhase::Flying};
    BlockPos block{0, 0, 0};
    uint64 bite{};
    std::vector<ActorUniqueID> vanillaViewers;
    std::vector<ActorUniqueID> customViewers;

    fishing::Visual visual(uint64 now) const {
        // 兼容现有客户端。未落水时令咬钩倒计时与剩余寿命相同，避免显示下沉。
        auto const untilBite = phase == HookPhase::Floating ? bite : end;
        return {owner, dimension.mValue, unsigned(end - now), unsigned(untilBite - now), pos, hookEffect, lineEffect};
    }
};

struct State {
    int dimension{};
    uint64 rocketReady{}, hookReady{}, rodReady{};
    Impulse motion;
    std::optional<Cast> cast;
    std::optional<BlockPos> anchor;
    bool predicted{};
};
std::unordered_map<ActorRuntimeID, State> states;

bool sendVisual(Player& viewer, fishing::HookPacket const& packet) {
#ifdef LL_PLAT_C
    if (viewer.mIsHostingPlayer) return fishing::receiveVisual(packet.visual);
#endif
    if (!fishing::HookPacket::canSendTo(viewer)) return false;
    packet.sendTo(viewer);
    return true;
}

// 同一次抛竿只向每位观察者发送一种外观，避免自定义浮标和原版鱼钩重叠。
void showHook(Player& player, Cast& cast, uint64 now) {
    fishing::HookPacket custom;
    custom.visual = cast.visual(now);
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::AddActor);
    auto& hook = static_cast<AddActorPacket&>(*packet);
    hook.mEntityId = cast.hookId;
    hook.mRuntimeId = cast.runtimeId;
    hook.mActorType = std::string{"minecraft:fishing_hook"};
    hook.mPos = cast.pos;
    hook.mVelocity = cast.velocity;
    hook.mRot = Vec2{0, 0};
    hook.mYHeadRotation = 0;
    hook.mYBodyRotation = 0;
    hook.mData->mData->push_back(DataItem::create(ActorDataIDs::Owner, player.getOrCreateUniqueID().rawID));
    player.getLevel().forEachPlayer([&](Player& viewer) {
        if (viewer.getDimensionId().mValue != cast.dimension.mValue || viewer.distanceToSqr(player) > 96.f * 96.f)
            return true;
        if (sendVisual(viewer, custom)) {
            cast.customViewers.push_back(viewer.getOrCreateUniqueID());
        } else {
            packet->sendTo(viewer);
            cast.vanillaViewers.push_back(viewer.getOrCreateUniqueID());
        }
        return true;
    });
}

// 只在飞行和首次碰撞时推送位置。入水后由客户端按剩余时间绘制浮标和鱼线。
void moveHook(Player& player, Cast const& cast, uint64 now) {
    auto& level = player.getLevel();
    if (!cast.customViewers.empty()) {
        fishing::HookPacket update;
        update.visual = cast.visual(now);
        for (auto id : cast.customViewers)
            if (auto* viewer = level.getPlayer(id)) sendVisual(*viewer, update);
    }
    if (cast.vanillaViewers.empty()) return;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::MoveAbsoluteActor);
    auto& move = static_cast<MoveActorAbsolutePacket&>(*packet).mMoveData.get();
    move.mRuntimeId = cast.runtimeId;
    move.mHeader->mRaw = 0;
    move.mPos = cast.pos;
    move.mRotX = move.mRotY = move.mRotYHead = move.mRotYBody = 0;
    move.mTicks = now;
    for (auto id : cast.vanillaViewers)
        if (auto* viewer = level.getPlayer(id)) packet->sendTo(*viewer);
    if (cast.phase != HookPhase::Flying) {
        auto stop = MinecraftPackets::createPacket(MinecraftPacketIds::SetActorMotion);
        auto& motion = static_cast<SetActorMotionPacket&>(*stop);
        motion.mRuntimeId = cast.runtimeId;
        motion.mMotion = Vec3{0, 0, 0};
        for (auto id : cast.vanillaViewers)
            if (auto* viewer = level.getPlayer(id)) stop->sendTo(*viewer);
    }
}

void clearCast(State& state, Level& level) {
    if (!state.cast) return;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::RemoveActor);
    static_cast<RemoveActorPacket&>(*packet).mEntityId = state.cast->hookId;
    fishing::HookPacket remove;
    remove.visual.owner = state.cast->owner;
    for (auto id : state.cast->customViewers)
        if (auto* viewer = level.getPlayer(id)) sendVisual(*viewer, remove);
    for (auto id : state.cast->vanillaViewers)
        if (auto* viewer = level.getPlayer(id)) packet->sendTo(*viewer);
    state.cast.reset();
}

State& stateFor(Player& player) {
    auto& state = states[player.getRuntimeID()];
    int const dimension = player.getDimensionId().mValue;
    if (state.dimension != dimension) {
        clearCast(state, player.getLevel());
        state = State{dimension};
    }
    return state;
}

void particle(Player& player, Vec3 const& pos, std::string const& effect) {
    if (effect.empty()) return;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::SpawnParticleEffect);
    auto& data = static_cast<SpawnParticleEffectPacket&>(*packet);
    data.mVanillaDimensionId = static_cast<unsigned char>(player.getDimensionId().mValue);
    data.mActorId = ActorUniqueID::INVALID_ID();
    data.mPos = pos;
    data.mEffectName = effect;
    packet->sendTo(player.getFeetBlockPos(), player.getDimensionId());
}

void line(Player& player, Vec3 const& end) {
    auto const eye = player.getEyePos();
    int const steps = std::clamp(static_cast<int>(player.distanceTo(end)), 2, 14);
    for (int i = 1; i < steps; ++i) {
        float const a = static_cast<float>(i) / steps;
        particle(player, Vec3{std::lerp(eye.x, end.x, a), std::lerp(eye.y - 0.3f, end.y, a),
                              std::lerp(eye.z, end.z, a)}, "minecraft:basic_crit_particle");
    }
}

void push(Actor& actor, Vec3 const& v) {
    actor.mBuiltInComponents->mStateVectorComponent->mPosDelta = v;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::SetActorMotion);
    auto& data = static_cast<SetActorMotionPacket&>(*packet);
    data.mRuntimeId = actor.getRuntimeID();
    data.mMotion = v;
    if (actor.isPlayer()) packet->sendTo(static_cast<Player&>(actor));
    else packet->sendTo(actor);
}

void sync(Player& player, State& state, Impulse const& motion) {
    state.motion = motion;
#ifdef LL_PLAT_C
    if (player.mIsHostingPlayer) {
        state.predicted = my_mod::elytra::receiveHostImpulse(player, motion);
        return;
    }
#endif
    state.predicted = ImpulsePacket::canSendTo(player);
    if (state.predicted) {
        ImpulsePacket packet;
        packet.motion = motion;
        packet.sendTo(player);
    }
}

bool boost(Player& player, ItemStack& item, Config c, State& state, uint64 now) {
    if (now < state.rocketReady || player.getVehicle()) return false;
    Impulse m;
    m.requireGliding = flag(c, "require_gliding", true);
    if (m.requireGliding && !player.isGliding()) return false;
    if (c.isMember("allowed_elytra")) {
        auto const& wing = player.getArmor(Slot::Torso);
        if (wing.isNull() || !contains(c["allowed_elytra"], wing.getTypeName())) return false;
    }
    m.ticks = count(c, "duration", 30, 1, 1200);
    m.speed = number(c, "max_speed", 2, 0.05f, 8);
    m.acceleration = number(c, "acceleration", 1, 0.01f, 4);
    m.horizontal = number(c, "horizontal_multiplier", 1, 0, 4);
    m.vertical = number(c, "vertical_multiplier", 1, 0, 4);
    state.rocketReady = now + count(c, "cooldown", 10);
    state.anchor.reset();
    sync(player, state, m);
    if (flag(c, "consume_item", true) && !player.isCreative()) item.remove(1);
    return true;
}

void damage(Player& player, ItemStack& item, Config c) {
    int cost = count(c, "durability_cost", 1, 0, 32767);
    if (cost && !player.isCreative()) item.hurtAndBreak(cost, &player);
}

bool grapple(Player& player, ItemStack& item, Config c, State& state, uint64 now) {
    if (now < state.hookReady || player.getVehicle()) return false;
    auto const range = number(c, "max_distance", 40, 1, 96);
    auto const speed = number(c, "pull_speed", 1.5f, 0.1f, 8);
    auto const hit = player.traceRay(range, true, true);
    if (!hit || player.distanceTo(hit.mPos) > range + 1) return false;
    if (hit.mType == HitResultType::Entity) {
        auto* target = hit.getEntity();
        if (!target || !target->isAlive() || !flag(c, "pull_entity", true) || !player.canAttack(*target)) return false;
        auto const from = target->getPosition();
        auto const to = player.getPosition();
        float const gain = speed / std::max(1.f, target->distanceTo(to));
        push(*target, Vec3{(to.x - from.x) * gain, (to.y - from.y) * gain + 0.22f, (to.z - from.z) * gain});
    } else {
        if (!flag(c, "pull_player", true) || player.isSneaking()) return false;
        Impulse m;
        m.mode = flag(c, "allow_swing", false) ? Impulse::Swing : Impulse::Pull;
        m.anchor = hit.mPos;
        m.speed = speed;
        m.resetFall = flag(c, "cancel_fall_damage", true);
        m.ticks = count(c, "duration", 30, 1, 1200);
        state.anchor = hit.mBlock;
        sync(player, state, m);
    }
    line(player, hit.mPos);
    state.hookReady = now + count(c, "cooldown", 20);
    damage(player, item, c);
    return true;
}

bool waterAt(Player& player, BlockPos const& block) {
    auto& region = player.getDimensionBlockSource();
    auto isWater = [](Block const& b) {
        auto const& name = b.getTypeName();
        return name == "minecraft:water" || name == "minecraft:flowing_water";
    };
    return isWater(region.getBlock(block)) || isWater(region.getLiquidBlock(block));
}

Vec3 launchVelocity(Player& player) {
    auto const look = player.getViewVector(1.f);
    auto const motion = player.getPosDelta();
    // 原版 FishingHook 将视线与持竿者速度合成，再归一化并加少量散布。
    Vec3 dir{look.x * 0.4f + motion.x, look.y * 0.4f + motion.y, look.z * 0.4f + motion.z};
    float length = std::hypot(dir.x, dir.y, dir.z);
    if (length < 0.001f) {
        dir = look;
        length = 1.f;
    }
    static thread_local std::mt19937 rng{std::random_device{}()};
    std::normal_distribution<float> spread{0.f, 0.0075f};
    auto speed = [&](float v) { return (v / length + spread(rng)) * 1.5f; };
    return Vec3{speed(dir.x), speed(dir.y), speed(dir.z)};
}

void advanceHook(Player& player, Cast& cast, uint64 now, bool launching = false) {
    auto const from = cast.pos;
    auto& v = cast.velocity;
    // 首帧从视点向前探到竿尖附近，避免贴脸显示，也避免贴墙时穿墙生成。
    float const step = launching ? 0.4f : 1.f;
    Vec3 const next{from.x + v.x * step, from.y + v.y * step, from.z + v.z * step};
    auto const hit = player.getDimensionBlockSource().clip(from, next, true, ShapeType::Collision, 6,
        false, false, &player, [](auto const&, auto const&, bool) { return true; }, true);
    // 每 tick 只检查实际飞过的线段，第一处碰撞截断后面的水面。
    auto distance = [&](Vec3 const& p) { return std::hypot(p.x - from.x, p.y - from.y, p.z - from.z); };
    bool const solid = hit.mType == HitResultType::Tile;
    bool const liquid = hit.mIsHitLiquid && (!solid || distance(hit.mLiquidPos) <= distance(hit.mPos));
    cast.pos = liquid ? hit.mLiquidPos : solid ? hit.mPos : next;
    if (liquid || solid) {
        cast.block = liquid ? hit.mLiquid : hit.mBlock;
        cast.phase = waterAt(player, cast.block) ? HookPhase::Floating : HookPhase::Grounded;
    }

    // 部分浅水只返回水底碰撞。沿已截断的轨迹补查液体层。
    if (cast.phase != HookPhase::Floating) {
        int const steps = std::max(1, int(std::ceil(distance(cast.pos) * 8.f)));
        std::optional<BlockPos> previous;
        for (int i = 0; i <= steps; ++i) {
            float const t = float(i) / steps;
            Vec3 p{std::lerp(from.x, cast.pos.x, t), std::lerp(from.y, cast.pos.y, t), std::lerp(from.z, cast.pos.z, t)};
            BlockPos cell{int(std::floor(p.x)), int(std::floor(p.y)), int(std::floor(p.z))};
            if (previous && *previous == cell) continue;
            previous = cell;
            if (!waterAt(player, cell)) continue;
            cast.phase = HookPhase::Floating;
            cast.block = cell;
            cast.pos = p;
            break;
        }
    }
    if (cast.phase == HookPhase::Flying) {
        if (!launching) v = Vec3{v.x * 0.92f, (v.y - 0.04f) * 0.92f, v.z * 0.92f};
    } else {
        v = Vec3{0, 0, 0};
        if (cast.phase == HookPhase::Floating) {
            cast.pos.y = float(cast.block.y) + 1.f;
            cast.bite = now + cast.waitTicks;
            cast.end = cast.bite + cast.windowTicks;
        } else {
            cast.end = now + 1200;
        }
    }
}

bool validCast(Player& player, Cast const& cast) {
    auto const& held = player.getSelectedItem();
    return player.getSelectedItemSlot() == cast.slot && !held.isNull() && held.getTypeName() == cast.rod
        && player.distanceTo(cast.pos) <= cast.range + 1
        && (cast.phase != HookPhase::Floating || waterAt(player, cast.block));
}

int roll(int low, int high) {
    static thread_local std::mt19937 rng{std::random_device{}()};
    return std::uniform_int_distribution<int>(low, high)(rng);
}

bool reelDrop(Player& player, Cast const& cast, Config c, ItemStack const& fish) {
    if (fish.isNull()) return false;
    auto* drop = player.getLevel().getSpawner().spawnItem(player.getDimensionBlockSource(), fish, &player, cast.pos, 0);
    if (!drop) return false;
    auto const to = player.getPosition();
    float const gain = number(c, "reel_speed", 1, 0.1f, 4) * 0.1f;
    drop->lerpMotion(Vec3{(to.x - cast.pos.x) * gain, (to.y - cast.pos.y) * gain + 0.28f, (to.z - cast.pos.z) * gain});
    return true;
}

bool catchFish(Player& player, ItemStack const& rod, Cast const& cast, Config c) {
    if (c.isMember("loot_table")) {
        auto const path = c["loot_table"].isString() ? c["loot_table"].asString("") : std::string{};
        auto& level = player.getLevel();
        auto* packs = level.getServerResourcePackManager();
        bool const validPath = path.starts_with("loot_tables/") && path.ends_with(".json")
                            && path.find("..") == std::string::npos;
        auto* table = packs && validPath ? level.getLootTables().lookupByName(path, *packs) : nullptr;
        if (!table) {
            logger.warn(tr("components.rod_loot_table", cast.rod, path));
            return false;
        }
        auto const attr = player.getAttribute(SharedAttributes::LUCK());
        float const luck = (attr.mPtr ? attr.mPtr->mCurrentValue : 0.f)
                         + EnchantUtils::getEnchantLevel(Enchant::Type::LuckOfTheSea, rod)
                         + number(c, "luck", 0, 0, 100);
        // 引擎内部创建上下文并逐池抽取。没有伤害来源或击杀者，鱼竿作为工具传入。
        auto drops = Util::LootTableUtils::generateRandomDeathLoot(*table, player, nullptr, &rod, nullptr, luck);
        bool caught = false;
        for (auto const& drop : drops) caught |= reelDrop(player, cast, c, drop);
        return caught;
    }

    // 旧版列表按收线判定消耗耐久，保持已有配置的行为。
    auto const& loot = c["loot"];
    auto const luck = number(c, "luck", 1, 0, 100);
    std::string id = "minecraft:cod";
    if (loot.isArray() && loot.size()) {
        // 按权重进行单次抽样，幸运倍率只作用于标记为宝物的条目。
        float total = 0;
        for (uint i = 0; i < loot.size(); ++i) {
            auto const& el = loot[i];
            if (!el.isObject() || !el["item"].isString()) continue;
            float weight = number(el, "weight", 1, 0, 100000);
            if (flag(el, "treasure", false)) weight *= luck;
            total += weight;
            if (weight > 0 && roll(0, 999999) < 1000000.f * weight / total) id = el["item"].asString("");
        }
        if (total == 0) return true;
    }
    ItemStack fish;
    fish.reinit(std::string_view{id}, 1, 0);
    reelDrop(player, cast, c, fish);
    return true;
}

bool fish(Player& player, ItemStack& item, Config c, State& state, uint64 now) {
    if (now < state.rodReady) return false;
    if (state.cast) {
        auto const cast = *state.cast;
        clearCast(state, player.getLevel());
        if (cast.phase == HookPhase::Floating && validCast(player, cast) && now >= cast.bite && now < cast.end) {
            if (catchFish(player, item, cast, c)) damage(player, item, c);
        }
    } else {
        int const minimum = count(c, "min_bite_ticks", 40, 1);
        int const maximum = count(c, "max_bite_ticks", std::max(120, minimum), minimum);
        auto effect = [&](char const* key, char const* fallback, bool optional = true) {
            auto const& field = c[key];
            auto id = field.isString() ? field.asString("") : std::string{fallback};
            return !optional && (id.empty() || id.size() > 128) ? std::string{fallback} : id;
        };
        auto& level = player.getLevel();
        state.cast = Cast{
            .rod = item.getTypeName(),
            .slot = player.getSelectedItemSlot(),
            .range = number(c, "max_distance", 24, 1, 96),
            .pos = player.getEyePos(),
            .velocity = launchVelocity(player),
            .waitTicks = roll(minimum, maximum),
            .windowTicks = count(c, "bite_window_ticks", 30, 1),
            .end = now + 300,
            .castParticle = effect("cast_particle", "minecraft:water_splash_particle"),
            .waitParticle = effect("wait_particle", "minecraft:basic_bubble_particle"),
            .biteParticle = effect("bite_particle", "minecraft:water_splash_particle"),
            .hookEffect = effect("hook_effect", "lynx:jade_float", false),
            .lineEffect = effect("line_effect", "lynx:silk_line", false),
            .hookId = level.getNewUniqueID(),
            .runtimeId = level.getNextRuntimeID(),
            .dimension = player.getDimensionId(),
            .owner = player.getRuntimeID().rawID,
        };
        auto& cast = *state.cast;
        advanceHook(player, cast, now, true);
        showHook(player, cast, now);
        if (cast.phase == HookPhase::Floating) particle(player, cast.pos, cast.castParticle);
    }
    state.rodReady = now + count(c, "cooldown", 5, 1);
    return true;
}

bool useRod(Player& player, ItemStack& item, HandSlot hand) {
    if (!isServerActor(player) || hand != HandSlot::Mainhand || item.isNull() || player.isSpectator() || !player.isAlive()) return false;
    auto const fields = lookup(ResourceKind::Item, item.getTypeName());
    auto const* c = fields.find("lynx:fishing_rod");
    if (!c || !c->isObject()) return false;
    auto& state = stateFor(player);
    if (fish(player, item, *c, state, player.getLevel().getCurrentTick().tickID)) {
        item_effects::playSound(player, (*c)["sound"]);
        item_effects::spawnParticles(player, (*c)["particles"]);
    }
    return true;
}

// 水面经常被客户端当作空气，浅水时也可能点中水底方块。
LL_TYPE_INSTANCE_HOOK(RodUse, ll::memory::HookPriority::Normal, GameMode, &GameMode::$useItem,
                      bool, ItemStack& item, HandSlot hand) {
    if (useRod(mPlayer, item, hand)) return true;
    return origin(item, hand);
}

LL_TYPE_INSTANCE_HOOK(RodUseOn, ll::memory::HookPriority::Normal, GameMode, &GameMode::$useItemOn,
                      InteractionResult, ItemStack& item, BlockPos const& at, uchar face, Vec3 const& hit,
                      HandSlot hand, Block const* block, bool first) {
    auto result = origin(item, at, face, hit, hand, block, first);
    if (first && !result.mSuccess && useRod(mPlayer, item, hand)) return {true, true};
    return result;
}

LL_TYPE_INSTANCE_HOOK(GearUse, ll::memory::HookPriority::Normal, ComponentItem, &ComponentItem::$use,
                      ItemStack&, ItemStack& item, Player& player, HandSlot hand) {
    if (!isServerActor(player) || hand != HandSlot::Mainhand || item.isNull() || player.isSpectator() || !player.isAlive())
        return origin(item, player, hand);
    auto const fields = lookup(ResourceKind::Item, item.getTypeName());
    using Action = bool (*)(Player&, ItemStack&, Config, State&, uint64);
    struct Handler { char const* key; Action use; };
    for (auto const& action : {Handler{"lynx:firework_boost", boost}, Handler{"lynx:grappling_hook", grapple}}) {
        auto const* c = fields.find(action.key);
        if (!c || !c->isObject()) continue;
        auto& state = stateFor(player);
        if (action.use(player, item, *c, state, player.getLevel().getCurrentTick().tickID)) {
            item_effects::playSound(player, (*c)["sound"]);
            item_effects::spawnParticles(player, (*c)["particles"]);
        }
        return item;
    }
    if (fields.has("lynx:fishing_rod") && useRod(player, item, hand)) return item;
    return origin(item, player, hand);
}
} // namespace

void tick(Player& player) {
    auto it = states.find(player.getRuntimeID());
    if (it == states.end()) return;
    auto& s = it->second;
    if (!player.isAlive() || player.isSpectator() || player.getDimensionId().mValue != s.dimension) {
        clearCast(s, player.getLevel());
        if (s.motion.ticks) sync(player, s, {});
        states.erase(it);
        return;
    }
    auto const now = player.getLevel().getCurrentTick().tickID;
    if (s.cast) {
        auto& cast = *s.cast;
        if (now >= cast.end || !validCast(player, cast)) {
            clearCast(s, player.getLevel());
        } else if (cast.phase == HookPhase::Flying) {
            advanceHook(player, cast, now);
            if (player.distanceTo(cast.pos) > cast.range + 1) {
                clearCast(s, player.getLevel());
            } else {
                moveHook(player, cast, now);
                if (cast.phase == HookPhase::Floating) particle(player, cast.pos, cast.castParticle);
            }
        } else if (cast.phase == HookPhase::Floating) {
            if (now >= cast.bite) {
                particle(player, cast.pos, cast.biteParticle);
                if (now == cast.bite) {
                    auto const fields = lookup(ResourceKind::Item, cast.rod);
                    if (auto* c = fields.find("lynx:fishing_rod")) item_effects::playSound(player, (*c)["bite_sound"]);
                }
            } else if (now % 5 == 0) particle(player, cast.pos, cast.waitParticle);
        }
    }
    if (s.motion.ticks) {
#ifdef LL_PLAT_C
        if (s.predicted && player.mIsHostingPlayer && s.motion.mode == Impulse::Boost) {
            if (my_mod::elytra::advanceHostBoost(player, s.motion) && now % 2 == 0)
                particle(player, player.getPosition(), "minecraft:basic_flame_particle");
        } else
#endif
        if ((s.anchor && player.getDimensionBlockSource().getBlock(*s.anchor).isAir()) || !s.motion.advance(player)) {
            sync(player, s, {});
            s.anchor.reset();
        } else {
            if (!s.predicted) push(player, player.getPosDelta());
            if (s.anchor && now % 5 == 0) line(player, s.motion.anchor);
            if (!s.anchor && now % 2 == 0) particle(player, player.getPosition(), "minecraft:basic_flame_particle");
        }
    }
    if (!s.cast && !s.motion.ticks && now >= std::max({s.rocketReady, s.hookReady, s.rodReady})) states.erase(it);
}

void leave(Player& player) {
    auto it = states.find(player.getRuntimeID());
    if (it == states.end()) return;
    clearCast(it->second, player.getLevel());
    states.erase(it);
}

bool install() {
    if (GearUse::hook() < 0) return false;
    if (GearAttack::hook() >= 0) {
        if (GearTarget::hook() >= 0) {
            if (RodUse::hook() >= 0) {
                if (RodUseOn::hook() >= 0) return true;
                RodUse::unhook();
            }
            GearTarget::unhook();
        }
        GearAttack::unhook();
    }
    GearUse::unhook();
    return false;
}

void resetWorld() { states.clear(); }

void stop() {
    RodUseOn::unhook();
    RodUse::unhook();
    GearTarget::unhook();
    GearAttack::unhook();
    GearUse::unhook();
    if (auto level = ll::service::getLevel(); level && !level->isClientSide()) {
        for (auto& [id, state] : states) clearCast(state, *level);
    }
    resetWorld();
}
} // namespace my_mod::components::gear
