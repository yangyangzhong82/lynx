#include "Components/ItemCombat.h"

#include "Components/Components.h"
#include "Components/DeathProtection.h"
#include "Components/ItemEffects.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/memory/Memory.h"
#include "mc/world/actor/CalculateAttackDamageSettings.h"
#include "mc/world/actor/Mob.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/components/ComponentItem.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/phys/AABB.h"
#include "mod/Global.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace my_mod::components::combat {
namespace {

ComponentView fields(Item const& item) {
    return lookup(ResourceKind::Item, item.mFullName->getString());
}

float number(Json::Value const& object, char const* key, float fallback) {
    auto const& value = object[key];
    if (!value.isNumeric()) return fallback;
    auto const result = static_cast<float>(value.asDouble(fallback));
    return std::isfinite(result) && result >= 0 ? result : fallback;
}

// 原版重锤按累计下落距离分段，触发高度不从距离里扣除。
float smashBonus(Json::Value const* config, float distance) {
    if (!config || !config->isObject() || distance <= number(*config, "min_fall_distance", 1.5f)) return 0;
    float const bonus = std::min(distance, 3.0f) * number(*config, "first_3", 4)
                      + std::clamp(distance - 3, 0.0f, 5.0f) * number(*config, "next_5", 2)
                      + std::max(distance - 8, 0.0f) * number(*config, "after_8", 1);
    return std::min(bonus, number(*config, "max_bonus_damage", bonus));
}

void shockwave(Mob& attacker, Actor& target, Json::Value const& wave) {
    if (!wave.isObject()) return;
    float const radius = number(wave, "radius", 2.5f);
    if (radius <= 0) return;
    float const strength = number(wave, "strength", 1.5f);
    float const vertical = number(wave, "vertical", 0.6f);
    auto const center = target.getPosition();
    Vec3 const extent{radius};
    AABB const bounds{center - extent, center + extent};
    auto nearby = target.getDimensionBlockSource().fetchEntities(ActorType::Mob, bounds, &target, {});
    for (auto const& entry : nearby) {
        auto& actor = *entry;
        if (&actor == &attacker || &actor == &target || actor.isType(ActorType::ArmorStand)
            || !actor.isAlive() || actor.isSpectator() || actor.getOwner() == &attacker) continue;
        if (actor.isPlayer() && (actor.isCreative() || !attacker.canAttack(actor))) continue;
        auto const delta = actor.getPosition() - center;
        float const distance = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (distance >= radius) continue;
        // 与原版重锤一样叠加速度，水平分量随距离衰减，竖直分量固定。
        float const scale = distance > 0.0001f ? strength * (1 - distance / radius) / distance : 0;
        auto& velocity = actor.mBuiltInComponents->mStateVectorComponent->mPosDelta.get();
        velocity.x += delta.x * scale;
        velocity.y += vertical;
        velocity.z += delta.z * scale;
    }
}

void smashEffects(Mob& attacker, Actor& target, Json::Value const& config, float distance) {
    auto const& reset = config["reset_fall_distance"];
    if (!reset.isBool() || reset.asBool(true)) attacker.setFallDistance(0);
    shockwave(attacker, target, config["shockwave"]);
    item_effects::playAnimation(attacker, config["animation"], "controller.animation.lynx.smash_attack");
    item_effects::spawnParticles(target, config["particles"]);
    auto const* sound = &config["sound"];
    if (!target.isOnGround()) {
        if (!config["air_sound"].isNull()) sound = &config["air_sound"];
    } else if (distance > number(config, "heavy_fall_distance", 5) && !config["heavy_sound"].isNull()) {
        sound = &config["heavy_sound"];
    }
    item_effects::playSound(target, *sound);
}

#ifdef LL_PLAT_S
using Toughness = int (*)(Item const*);
using Resistance = float (*)(Item const*);

// 两个护甲属性的默认实现都被编译器折叠，直接 Hook 函数地址会影响其他类型。
// 仅替换 ComponentItem 的虚表槽，保留原函数供未声明组件的物品使用。
struct Slot {
    unsigned index;
    void* replacement;
    void* original{};
};

std::array<Slot, 2> slots{};
void** componentTable{};
#endif
std::mutex tableMutex;
bool installed{};

// 在原版应用力量、虚弱和暴击之前加入重击伤害，只修改本次计算的参数副本。
LL_TYPE_INSTANCE_HOOK(
    SmashDamage, ll::memory::HookPriority::Normal, Mob, &Mob::calculateAttackDamage,
    float, Actor const& target, CalculateAttackDamageSettings const& settings
) {
    if (!settings.mApplyCarriedItemBonus || !isServerActor(*this)) return origin(target, settings);
    auto const& stack = getCarriedItem();
    if (!stack.mItem) return origin(target, settings);
    float const distance = getFallDistance();
    if (distance <= 0 || isGliding()) return origin(target, settings);
    auto const view = fields(*stack.mItem);
    float const extra = smashBonus(view.find("lynx:smash_attack"), distance);
    if (extra <= 0) return origin(target, settings);
    auto adjusted = settings;
    adjusted.mBonusDamage += extra;
    logger.debug(tr("components.smash_damage", stack.getTypeName(), getFallDistance(), extra));
    return origin(target, adjusted);
}

#ifdef LL_PLAT_S
int toughness(Item const* item) {
    auto const value = readArmor(fields(*item)).toughness;
    if (value >= 0) return value;
    return reinterpret_cast<Toughness>(slots[0].original)(item);
}

float resistance(Item const* item) {
    auto const value = readArmor(fields(*item)).resistance;
    if (value >= 0) return value;
    return reinterpret_cast<Resistance>(slots[1].original)(item);
}

void attach(void** table) {
    for (auto& slot : slots) {
        auto& entry = table[slot.index];
        slot.original = entry;
        ll::memory::modify(&entry, sizeof(entry), [&] { entry = slot.replacement; });
    }
    componentTable = table;
}

// 在基类构造完成时取表，避免误改钓鱼竿等派生类自己的虚表。
LL_TYPE_INSTANCE_HOOK(
    ComponentCtor, ll::memory::HookPriority::Normal, ComponentItem, &ComponentItem::$ctor,
    void*, std::string const& name, short id, cereal::ReflectionCtx const& ctx
) {
    auto* result = origin(name, id, ctx);
    std::scoped_lock lock(tableMutex);
    if (installed && !componentTable) attach(*reinterpret_cast<void***>(result));
    return result;
}
#endif

// 伤害预估也可能调用 calculateAttackDamage，只有命中回调才消耗这次下落距离。
LL_TYPE_INSTANCE_HOOK(
    SmashHit, ll::memory::HookPriority::Normal, ComponentItem, &ComponentItem::$hurtActor,
    void, ItemStack& stack, Actor& target, Mob& attacker
) {
    if (!isServerActor(attacker)) return origin(stack, target, attacker);
    float const distance = attacker.getFallDistance();
    if (distance <= 0 || attacker.isGliding()) return origin(stack, target, attacker);
    auto const view = fields(*this);
    auto const* config = view.find("lynx:smash_attack");
    bool const smash = smashBonus(config, distance) > 0;
    origin(stack, target, attacker);
    if (smash) smashEffects(attacker, target, *config, distance);
}

} // namespace

static bool installArmor() {
#ifdef LL_PLAT_S
    auto armor = ll::memory::getVtableIndex(&Item::getToughnessValue);
    auto knockback = ll::memory::getVtableIndex(&Item::getKnockbackResistanceValue);
    if (!armor || !knockback) return false;
    slots = {{
        {*armor, ll::memory::toFuncPtr(&toughness)},
        {*knockback, ll::memory::toFuncPtr(&resistance)},
    }};
    return ComponentCtor::hook() >= 0;
#else
    // 客户端由 ArmorClient 统一提供本地属性与联机服务器同步值。
    return true;
#endif
}

static void removeArmor() {
#ifdef LL_PLAT_S
    ComponentCtor::unhook();
    if (!componentTable) return;
    for (auto const& slot : slots) {
        auto& entry = componentTable[slot.index];
        if (entry == slot.replacement) {
            ll::memory::modify(&entry, sizeof(entry), [&] { entry = slot.original; });
        }
    }
#endif
}

bool install() {
    std::scoped_lock lock(tableMutex);
    if (installed) return true;
    if (!installArmor()) return false;
    if (SmashHit::hook() < 0) {
        removeArmor();
        return false;
    }
    if (SmashDamage::hook() < 0) {
        SmashHit::unhook();
        removeArmor();
        return false;
    }
    if (!death_protection::install()) {
        SmashDamage::unhook();
        SmashHit::unhook();
        removeArmor();
        return false;
    }
#ifdef LL_PLAT_S
    if (componentTable) attach(componentTable);
#endif
    installed = true;
    return true;
}

void stop() {
    std::scoped_lock lock(tableMutex);
    if (!installed) return;
    installed = false;
    death_protection::stop();
    SmashDamage::unhook();
    SmashHit::unhook();
    removeArmor();
}

} // namespace my_mod::components::combat
