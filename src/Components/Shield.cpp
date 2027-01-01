#include "Components/Shield.h"

#include "Components/Components.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/string/HashedString.h"
#ifdef LL_PLAT_C
#include <nlohmann/json.hpp>
#else
#include "mc/deps/json/Reader.h"
#endif
#include "mc/deps/shared_types/legacy/LevelSoundEvent.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/packet/SetActorMotionPacket.h"
#include "mc/server/ServerPlayer.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorHurtResult.h"
#include "mc/world/actor/HurtParameters.h"
#include "mc/world/actor/provider/SynchedActorDataAccess.h"
#include "mc/world/attribute/AttributeInstance.h"
#include "mc/world/attribute/AttributeInstanceConstRef.h"
#include "mc/world/attribute/AttributeModifier.h"
#include "mc/world/attribute/MutableAttributeWithContext.h"
#include "mc/world/attribute/SharedAttributes.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"
#include "mod/Entry.h"
#include "mod/Global.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace my_mod::components::shield {
namespace {
using Cause = SharedTypes::Legacy::ActorDamageCause;
constexpr auto vanilla = "minecraft:shield";
constexpr float sneakSpeed = 0.3f;
constexpr mce::UUID speedId{0xc76d0236d79a4fb4, 0xa159dc3aab90039f};
const HashedString shieldCooldown{vanilla};

struct Shield {
    HandSlot hand;
    std::string name;
    float reduction;
    float angle;
    int cost;
    int delay;
    float verticalAngle;
    float resistance;
    float knockback;
    float speed;
    float maxDamage;
    float minDamage;
    float wearMultiplier;
    int disableDuration;
    bool canDisable;
    bool allowAttack;

    float absorbed(float damage) const {
        if (damage < minDamage) return 0;
        float const amount = damage * reduction;
        return maxDamage < 0 ? amount : std::min(amount, maxDamage);
    }

    int wear(float absorbedDamage) const {
        return static_cast<int>(std::min(32767.f, cost + std::ceil(absorbedDamage * wearMultiplier)));
    }
};

struct Raised {
    Shield shield;
    int slot;
    uint64 since;
};
std::unordered_map<ActorRuntimeID, Raised> raised;
#ifdef LL_PLAT_C
std::unordered_map<std::string, Shield> overrides;
#else
Json::Value overrides;
#endif

template <class Config>
bool readFlag(Config const& value, char const* key, bool fallback) {
    if constexpr (std::is_same_v<Config, Json::Value>) {
        return value[key].isBool() ? value[key].asBool(fallback) : fallback;
    } else {
        auto it = value.find(key);
        return it != value.end() && it->is_boolean() ? it->template get<bool>() : fallback;
    }
}

template <class Config>
float number(Config const& value, char const* key, float fallback, float minimum, float maximum) {
    float result = fallback;
    if constexpr (std::is_same_v<Config, Json::Value>) {
        auto const& raw = value[key];
        if (raw.isNumeric()) result = static_cast<float>(raw.asDouble(fallback));
    } else {
        auto it = value.find(key);
        if (it != value.end() && it->is_number()) result = it->template get<float>();
    }
    return std::isfinite(result) ? std::clamp(result, minimum, maximum) : fallback;
}

Shield readShield(HandSlot hand, std::string name, auto const& config) {
    constexpr auto unlimited = std::numeric_limits<float>::max();
    return {
        .hand = hand,
        .name = std::move(name),
        .reduction = number(config, "damage_reduction", 1, 0, 1),
        .angle = number(config, "angle", 180, 1, 360),
        .cost = static_cast<int>(number(config, "durability_cost", 1, 0, 32767)),
        .delay = static_cast<int>(number(config, "blocking_delay", 5, 0, 72000)),
        .verticalAngle = number(config, "vertical_angle", 180, 1, 180),
        .resistance = number(config, "knockback_resistance", 1, 0, 1),
        .knockback = number(config, "knockback", 0.5f, 0, 10),
        .speed = number(config, "movement_speed", sneakSpeed, 0, 1),
        .maxDamage = number(config, "max_block_damage", -1, -1, unlimited),
        .minDamage = number(config, "min_block_damage", 0, 0, unlimited),
        .wearMultiplier = number(config, "durability_multiplier", 0, 0, 32767),
        .disableDuration = static_cast<int>(number(config, "disable_duration", 100, 0, 72000)),
        .canDisable = readFlag(config, "can_disable", true),
        .allowAttack = readFlag(config, "allow_attack", false),
    };
}

std::optional<Shield> heldShield(Player& player) {
    for (auto hand : {HandSlot::Offhand, HandSlot::Mainhand}) {
        auto const& item = player.getItemInHandSlot(hand);
        if (item.isNull()) continue;
        auto name = item.getTypeName();
        auto const view = lookup(ResourceKind::Item, name);
        auto const* config = view.find("lynx:shield");
#ifdef LL_PLAT_C
        if (!config) {
            if (auto it = overrides.find(name); it != overrides.end()) {
                auto shield = it->second;
                shield.hand = hand;
                return shield;
            }
        }
#else
        if (!config && overrides.isMember(name)) config = &std::as_const(overrides)[name];
#endif
        if (!config || !config->isObject()) {
            if (name == vanilla) return std::nullopt; // 未覆写的原版副手盾仍然优先。
            continue;
        }
        return readShield(hand, std::move(name), *config);
    }
    return std::nullopt;
}

void setShieldSpeed(Player& player, float speed) {
    auto attribute = player.getMutableAttribute(SharedAttributes::MOVEMENT_SPEED());
    AttributeInstance* instance = attribute.mInstance->mPtr;
    if (!instance) return;
    if (speed == sneakSpeed) {
        instance->removeModifier(speedId, attribute.mContext);
        return;
    }
    // 潜行本身已有 0.3 倍率，附加修饰符只补足两者的比例。
    instance->addModifier(std::make_shared<AttributeModifier>(
        speedId, "lynx:shield", speed / sneakSpeed - 1.f,
        AttributeModifierOperation::OperationMultiplyTotal, AttributeOperands::OperandCurrent, false
    ), attribute.mContext);
}

void lowerShield(Player& player) {
    auto it = raised.find(player.getRuntimeID());
    if (it == raised.end()) return;
    bool const modified = it->second.shield.speed != sneakSpeed;
    raised.erase(it);
    if (modified) setShieldSpeed(player, sneakSpeed);
}

int shieldSlot(Player& player, HandSlot hand) {
    return hand == HandSlot::Mainhand ? player.getSelectedItemSlot() : -1;
}

Raised const* activeShield(Player& player) {
    if (!player.getStatusFlag(ActorFlags::Blocking)) return nullptr;
    auto const it = raised.find(player.getRuntimeID());
    if (it == raised.end()) return nullptr;
    auto const& state = it->second;
    auto const& held = player.getItemInHandSlot(state.shield.hand);
    if (held.isNull() || held.getTypeName() != state.shield.name ||
        shieldSlot(player, state.shield.hand) != state.slot) return nullptr;
    return &state;
}

// normalTick 负责潜行、使用物品、游泳等判定，两种盾统一从举盾的这一 tick 起算。
LL_TYPE_INSTANCE_HOOK(ShieldTick, ll::memory::HookPriority::Normal, ServerPlayer, &ServerPlayer::$normalTick, void) {
    origin();
    if (!isServerActor(*this)) return;
    if (getStatusFlag(ActorFlags::Blocking) && isAlive() && !isSpectator()) {
        auto shield = heldShield(*this);
        if (shield && getItemCooldownLeft(shieldCooldown) > 0) {
            SynchedActorDataAccess::setActorFlag(getEntityContext(), ActorFlags::Blocking, false);
        } else if (shield) {
            int const slot = shieldSlot(*this, shield->hand);
            auto it = raised.find(getRuntimeID());
            bool const changed = it == raised.end() || it->second.slot != slot || it->second.shield.name != shield->name;
            if (changed) {
                lowerShield(*this);
                float const speed = shield->speed;
                raised.emplace(getRuntimeID(), Raised{std::move(*shield), slot, getLevel().getCurrentTick().tickID});
                if (speed != sneakSpeed) setShieldSpeed(*this, speed);
            }
            SynchedActorDataAccess::setActorFlag(getEntityContext(), ActorFlags::TransitionBlocking, changed);
            return;
        }
    }
    lowerShield(*this);
}

LL_TYPE_INSTANCE_HOOK(ShieldLeave, ll::memory::HookPriority::Normal, ServerPlayer, &ServerPlayer::disconnect, void) {
    lowerShield(*this);
    origin();
}

LL_TYPE_INSTANCE_HOOK(ShieldDeath, ll::memory::HookPriority::Normal, ServerPlayer, &ServerPlayer::$die,
                      void, ActorDamageSource const& source) {
    lowerShield(*this);
    origin(source);
}

bool ready(Player& player, Shield const& shield) {
    if (player.getItemCooldownLeft(shieldCooldown) > 0) return false;
    auto const* state = activeShield(player);
    if (!state || state->shield.hand != shield.hand || state->shield.name != shield.name) return shield.delay == 0;
    return player.getLevel().getCurrentTick().tickID >= state->since + shield.delay;
}

LL_TYPE_INSTANCE_HOOK(ShieldBlocking, ll::memory::HookPriority::Normal, Player, &Player::$isBlocking, bool) {
    if (!isServerActor(*this) || !getStatusFlag(ActorFlags::Blocking)) return origin();
    auto shield = heldShield(*this);
    return shield ? ready(*this, *shield) : origin();
}

using Attack = ActorHurtResult (Player::*)(Actor&, Cause const&, Player::AttackParameters const&);
LL_TYPE_INSTANCE_HOOK(
    ShieldAttack, ll::memory::HookPriority::Normal, Player, static_cast<Attack>(&Player::attack),
    ActorHurtResult, Actor& target, Cause const& cause, Player::AttackParameters const& parameters
) {
    if (!isServerActor(*this)) return origin(target, cause, parameters);
    auto const* state = activeShield(*this);
    if (state && !state->shield.allowAttack) return ActorHurtResult{};
    return origin(target, cause, parameters);
}

bool blockable(ActorDamageSource const& source) {
    switch (source.mCause) {
    case Cause::Contact: return source.getDamagingEntityType() == ActorType::Pufferfish;
    case Cause::EntityAttack:
    case Cause::Projectile:
    case Cause::BlockExplosion:
    case Cause::EntityExplosion:
    case Cause::Thorns:
    case Cause::Fireworks:
    case Cause::MaceSmash: return true;
    default: return false;
    }
}

Actor* sourceActor(Player& player, ActorDamageSource const& source) {
    auto& level = player.getLevel();
    // 原版弹射物取直接来源，实体爆炸优先取实际造成伤害的实体。
    auto* from = level.fetchEntity(source.getEntityUniqueID(), false);
    if (!from || source.mCause == Cause::EntityExplosion) {
        if (auto* damaging = level.fetchEntity(source.getDamagingEntityUniqueID(), false)) from = damaging;
    }
    return from;
}

bool inArc(Player& player, Actor const* from, Shield const& shield) {
    if (!from) return true; // 与原版无实体来源的爆炸一致。
    auto const delta = from->getPosition() - player.getPosition();
    float const distance = std::hypot(delta.x, delta.z);
    constexpr float radians = std::numbers::pi_v<float> / 180.f;
    if (shield.verticalAngle < 180) {
        // 玩家俯角为正，攻击来源在上方时相对俯角为负。
        float const pitch = std::atan2(-delta.y, distance) / radians;
        if (std::abs(pitch - player.getRotation().x) > shield.verticalAngle * 0.5f) return false;
    }
    if (shield.angle >= 360 || distance == 0) return true;
    auto const yaw = player.getRotation().y * radians;
    auto const dot = delta.z * std::cos(yaw) - delta.x * std::sin(yaw);
    if (shield.angle == 180) return dot > 0;
    return dot >= distance * std::cos(shield.angle * 0.5f * radians);
}

// 原版 _hurt 内部会再次调用 isDamageBlocked，并对原版盾副本调用 hurtAndBreak。
// 只改写当前玩家、当前伤害来源的判定，嵌套伤害返回时恢复外层状态。
struct Hit {
    Player* player;
    ActorDamageSource const* source;
    bool nativeBlock;
    int cost;
    float resistance;
    static inline thread_local Hit* current{};
    Hit* previous = std::exchange(current, this);
    ~Hit() { current = previous; }
};

LL_TYPE_INSTANCE_HOOK(
    ShieldCheck, ll::memory::HookPriority::Normal, Player, &Player::$isDamageBlocked,
    bool, ActorDamageSource const& source
) {
    auto* hit = Hit::current;
    if (hit && hit->player == this && hit->source == &source) return hit->nativeBlock;
    if (!isServerActor(*this) || !getStatusFlag(ActorFlags::Blocking) || !blockable(source)) return origin(source);
    auto const shield = heldShield(*this);
    if (!shield) return origin(source);
    // 预判时没有来伤数值，限额和最低门槛交给 _hurt 决定。
    return shield->reduction == 1 && shield->minDamage == 0 && shield->maxDamage < 0 &&
           ready(*this, *shield) && inArc(*this, sourceActor(*this, source), *shield);
}

// ServerPlayer 在 Mob::knockback 返回后同步速度，只缩放本次伤害产生的增量。
LL_TYPE_INSTANCE_HOOK(
    ShieldKnockback, ll::memory::HookPriority::Normal, Mob, &Mob::$knockback,
    void, Actor* source, float damage, float xd, float zd, KnockbackParameters const& parameters
) {
    auto* hit = Hit::current;
    if (!hit || hit->player != static_cast<Mob*>(this) || hit->resistance == 0)
        return origin(source, damage, xd, zd, parameters);
    if (hit->resistance == 1) return;
    auto const before = getPosDelta();
    origin(source, damage, xd, zd, parameters);
    auto& motion = mBuiltInComponents->mStateVectorComponent->mPosDelta.get();
    motion.x = std::lerp(motion.x, before.x, hit->resistance);
    motion.y = std::lerp(motion.y, before.y, hit->resistance);
    motion.z = std::lerp(motion.z, before.z, hit->resistance);
}

LL_TYPE_INSTANCE_HOOK(
    ShieldWear, ll::memory::HookPriority::Normal, ItemStackBase, &ItemStackBase::hurtAndBreak,
    bool, int amount, Actor* owner
) {
    auto* hit = Hit::current;
    if (hit && hit->nativeBlock && hit->player == owner && getTypeName() == vanilla) {
        if (hit->cost == 0 || owner->isCreative()) return false;
        amount = hit->cost;
    }
    return origin(amount, owner);
}

void pushAway(Actor& actor, Vec3 const& from, float strength) {
    if (strength <= 0) return;
    auto const delta = actor.getPosition() - from;
    float const distance = std::hypot(delta.x, delta.z);
    if (distance == 0) return;
    auto const resistance = actor.getAttribute(SharedAttributes::KNOCKBACK_RESISTANCE());
    if (resistance.mPtr) strength *= 1.f - std::clamp(resistance.mPtr->mCurrentValue, 0.f, 1.f);
    if (strength <= 0) return;
    auto& motion = actor.mBuiltInComponents->mStateVectorComponent->mPosDelta.get();
    motion.x += delta.x * strength / distance;
    motion.z += delta.z * strength / distance;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::SetActorMotion);
    auto& data = static_cast<SetActorMotionPacket&>(*packet);
    data.mRuntimeId = actor.getRuntimeID();
    data.mMotion = motion;
    if (actor.isPlayer()) packet->sendTo(static_cast<Player&>(actor));
    else packet->sendTo(actor);
}

void applyBlock(Player& player, Shield const& shield, int cost, Actor* attacker) {
    player.playSynchronizedSound(SharedTypes::Legacy::LevelSoundEvent::ShieldBlock, player.getPosition(), -1, false, {});
    SynchedActorDataAccess::setActorFlag(player.getEntityContext(), ActorFlags::BlockedUsingShield, true);
    if (attacker && attacker != &player) {
        pushAway(*attacker, player.getPosition(), shield.knockback);
        if (shield.canDisable && shield.disableDuration > 0 && attacker->canDisableShield()) {
            player.startItemCooldown(shieldCooldown, shield.disableDuration, true);
            SynchedActorDataAccess::setActorFlag(player.getEntityContext(), ActorFlags::Blocking, false);
            lowerShield(player);
        }
    }
    if (cost == 0 || player.isCreative()) return;
    auto const& held = player.getItemInHandSlot(shield.hand);
    if (held.isNull() || held.getTypeName() != shield.name) return;
    ItemStack updated(held);
    if (updated.hurtAndBreak(cost, &player)) {
        SynchedActorDataAccess::setActorFlag(player.getEntityContext(), ActorFlags::BlockedUsingDamagedShield, true);
    }
    if (shield.hand == HandSlot::Offhand) player.setOffhandSlot(updated);
    else player.setCarriedItem(updated);
    if (updated.isNull()) lowerShield(player);
}

LL_TYPE_INSTANCE_HOOK(
    ShieldHurt, ll::memory::HookPriority::Normal, Player, &Player::$_hurt,
    ActorHurtResult, ActorDamageSource const& source, float damage, HurtParameters const& parameters
) {
    if (damage <= 0 || !isServerActor(*this) || !getStatusFlag(ActorFlags::Blocking) || !blockable(source) || !isAlive() || isSpectator())
        return origin(source, damage, parameters);
    auto const shield = heldShield(*this);
    if (!shield) return origin(source, damage, parameters);
    auto* from = sourceActor(*this, source);
    float const absorbed = ready(*this, *shield) && inArc(*this, from, *shield) ? shield->absorbed(damage) : 0;
    bool const full = absorbed >= damage;
    bool const melee = source.mCause == Cause::EntityAttack || source.mCause == Cause::MaceSmash;
    // 保留原版盾对弹射物（含穿透箭）的处理。近战统一接管，避免原版再次击退或破盾。
    Hit hit{this, &source, full && !melee && shield->name == vanilla, shield->wear(absorbed),
            absorbed > 0 ? shield->resistance : 0.f};
    if (absorbed <= 0) return origin(source, damage, parameters);
    if (full) {
        auto const position = from ? from->getPosition() : getPosition();
        ActorHurtResult result{};
        if (hit.nativeBlock) result = origin(source, damage, parameters);
        else applyBlock(*this, *shield, hit.cost, melee ? from : nullptr);
        if (from && parameters.mKnockback && result.mType == ActorHurtResult::Type::NotHurt)
            pushAway(*this, position, (0.4f + parameters.mExtraKnockbackPower) * (1.f - shield->resistance));
        return result;
    }
    auto result = origin(source, damage - absorbed, parameters);
    if (result.mType == ActorHurtResult::Type::DamageProcessed && result.mDamageAmount->value_or(0) > 0) {
        if (shield->resistance == 1) result.mShouldAllowKnockback = false;
        applyBlock(*this, *shield, hit.cost, melee ? sourceActor(*this, source) : nullptr);
    }
    return result;
}

struct Hook {
    int (*install)(bool);
    bool (*remove)(bool);
};
constexpr std::array hooks{
    Hook{ShieldTick::hook, ShieldTick::unhook},
    Hook{ShieldLeave::hook, ShieldLeave::unhook},
    Hook{ShieldDeath::hook, ShieldDeath::unhook},
    Hook{ShieldBlocking::hook, ShieldBlocking::unhook},
    Hook{ShieldAttack::hook, ShieldAttack::unhook},
    Hook{ShieldCheck::hook, ShieldCheck::unhook},
    Hook{ShieldWear::hook, ShieldWear::unhook},
    Hook{ShieldKnockback::hook, ShieldKnockback::unhook},
    Hook{ShieldHurt::hook, ShieldHurt::unhook},
};
size_t installed = 0;
} // namespace

bool install() {
    auto path = Entry::getInstance().getSelf().getConfigDir() / "shield.json";
#ifdef LL_PLAT_C
    // 客户端在 DllMain 加载模组，此时不调用游戏的 Json::Reader。
    if (std::ifstream file{path}; file) {
        auto root = nlohmann::json::parse(file, nullptr, false, true);
        if (!root.is_object()) {
            logger.warn(tr("components.shield_invalid"));
        } else {
            for (auto const& [name, config] : root.items()) {
                if (config.is_object()) overrides.emplace(name, readShield(HandSlot::Offhand, name, config));
            }
        }
    }
    if (auto it = overrides.find(vanilla); it != overrides.end()) {
        auto const& shield = it->second;
#else
    if (std::ifstream file{path}; file) {
        std::string data{std::istreambuf_iterator<char>{file}, {}};
        if (!Json::Reader{}.parse(data, overrides, false) || !overrides.isObject()) {
            overrides = Json::Value{};
            logger.warn(tr("components.shield_invalid"));
        }
    }
    if (overrides.isObject() && std::as_const(overrides)[vanilla].isObject()) {
        auto const shield = readShield(HandSlot::Offhand, vanilla, std::as_const(overrides)[vanilla]);
#endif
        logger.info(tr("components.shield_vanilla", shield.reduction, shield.angle, shield.cost));
    }
    for (; installed < hooks.size(); ++installed) {
        if (hooks[installed].install(true) < 0) {
            stop();
            return false;
        }
    }
    return true;
}

void resetWorld() { raised.clear(); }

void stop() {
    while (installed) hooks[--installed].remove(true);
    if (auto level = ll::service::getLevel(); level && !raised.empty()) {
        level->forEachPlayer([](Player& player) {
            lowerShield(player);
            return true;
        });
    }
    resetWorld();
    overrides = {};
}
} // namespace my_mod::components::shield
