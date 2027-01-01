#include "Components/DeathProtection.h"

#include "Components/Components.h"
#include "Components/ItemEffects.h"
#include "Totem/Popup.h"
#include "ll/api/memory/Hook.h"
#include "mc/deps/shared_types/legacy/LevelEvent.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorEvent.h"
#include "mc/world/actor/Mob.h"
#include "mc/world/attribute/AttributeInstance.h"
#include "mc/world/attribute/BaseAttributeMap.h"
#include "mc/world/attribute/MutableAttributeWithContext.h"
#include "mc/world/attribute/SharedAttributes.h"
#include "mc/world/effect/MobEffectIds.h"
#include "mc/world/effect/MobEffectInstance.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"
#include <algorithm>

namespace my_mod::components::death_protection {
namespace {

void playTotemSound(Mob& mob, Json::Value const& sound) {
    if (sound.isNull() || sound.isBool()) {
        if (sound.isNull() || sound.asBool(true)) {
            mob.getLevel().broadcastLocalEvent(mob.getDimensionBlockSource(), SharedTypes::Legacy::LevelEvent::SoundTotemUsed,
                                               mob.getPosition(), 0);
        }
        return;
    }
    item_effects::playSound(mob, sound);
}

void applyEffect(Mob& mob, unsigned id, int ticks, int amplifier) {
    MobEffectInstance effect(id, EffectDuration{ticks});
    effect.mAmplifier = amplifier;
    mob.addEffect(effect);
}

void applyEffects(Mob& mob, Json::Value const& effects) {
    if (effects.isNull()) {
        applyEffect(mob, static_cast<unsigned>(MobEffectIds::Regeneration), 900, 1);
        applyEffect(mob, static_cast<unsigned>(MobEffectIds::Absorption), 100, 1);
        applyEffect(mob, static_cast<unsigned>(MobEffectIds::FireResistance), 800, 0);
        return;
    }
    if (!effects.isArray()) return;
    for (unsigned i = 0; i < effects.size(); ++i) {
        auto const& entry = effects[i];
        if (!entry.isObject() || !entry["effect"].isString() || !entry["duration"].isInt()) continue;
        auto name = entry["effect"].asString("");
        if (name.starts_with("minecraft:")) name.erase(0, 10);
        int const ticks = entry["duration"].asInt(0);
        int const amplifier = entry["amplifier"].isInt() ? entry["amplifier"].asInt(0) : 0;
        if (ticks <= 0 || amplifier < 0 || amplifier > 255) continue;
        if (auto const* effect = MobEffect::getByName(name)) applyEffect(mob, effect->mId, ticks, amplifier);
    }
}

std::optional<float> activate(Mob& mob, ItemStack const& stack, bool offhand) {
    if (stack.isNull()) return std::nullopt;
    auto const view = lookup(ResourceKind::Item, stack.getTypeName());
    auto const* config = view.find("lynx:death_protection");
    if (!config || !config->isObject()) return std::nullopt;

    auto const& health = SharedAttributes::HEALTH();
    auto attr = mob.getMutableAttribute(health);
    auto* instance = attr.mInstance->mPtr;
    auto* attributes = attr.mContext->mAttributeMap;
    if (!instance || !attributes || instance->mCurrentMaxValue <= 0) return std::nullopt;
    auto const& amount = (*config)["health"];
    float const requested = amount.isNumeric() ? static_cast<float>(amount.asDouble(1)) : 1.0f;
    float const target = std::min(std::max(requested, 1.0f), instance->mCurrentMaxValue);
    // 原版致死判定还会使用返回的生命恢复量决定是否调用 die。
    float const before = instance->mCurrentValue;
    if (!attributes->setCurrentValue(health, target)) return std::nullopt;

    auto const& consume = (*config)["consume"];
    if (!consume.isBool() || consume.asBool(true)) {
        ItemStack remaining(stack);
        remaining.remove(1);
        if (offhand) mob.setOffhandSlot(remaining);
        else mob.setCarriedItem(remaining);
    }
    auto const& clear = (*config)["clear_effects"];
    if (!clear.isBool() || clear.asBool(true)) mob.removeAllEffects();
    applyEffects(mob, (*config)["effects"]);
    auto const& showTotem = (*config)["show_totem"];
    if (!showTotem.isBool() || showTotem.asBool(true)) {
        int data = 0;
        auto const& popup = (*config)["popup_item"];
        if (mob.isPlayer() && popup.isString()) {
            auto item = mob.getLevel().getItemRegistry().lookupByNameNoAlias(std::string_view{popup.asString("")});
            if (item && item->mId != 0) data = totem_popup::encode(item->mId);
        }
        mob.getLevel().broadcastActorEvent(mob, ActorEvent::TalismanActivate, data, std::nullopt);
    }
    item_effects::playAnimation(mob, (*config)["animation"], "controller.animation.lynx.death_protection");
    item_effects::spawnParticles(mob, (*config)["particles"]);
    playTotemSound(mob, (*config)["sound"]);
    return target - std::min(before, 0.0f);
}

LL_TYPE_INSTANCE_HOOK(
    DeathProtection, ll::memory::HookPriority::Normal, Mob, &Mob::checkTotemDeathProtection,
    std::optional<float>, ActorDamageSource const& damage
) {
    auto result = origin(damage);
    using Cause = SharedTypes::Legacy::ActorDamageCause;
    if (result || !isServerActor(*this) || damage.mCause == Cause::Void || damage.mCause == Cause::SelfDestruct) return result;
    if (auto main = activate(*this, getCarriedItem(), false)) return main;
    return activate(*this, getOffhandSlot(), true);
}

} // namespace

bool install() { return DeathProtection::hook() >= 0; }
void stop() { DeathProtection::unhook(); }

} // namespace my_mod::components::death_protection
