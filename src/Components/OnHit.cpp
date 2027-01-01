#include "Components/OnHit.h"

#include "Components/Components.h"
#include "Components/ItemEffects.h"
#include "mod/Entry.h"
#include "mod/Global.h"
#include "ll/api/memory/Hook.h"
#include "mc/deps/json/Reader.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorHurtResult.h"
#include "mc/world/effect/MobEffectInstance.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/Tick.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <unordered_map>
#include <utility>

namespace my_mod::components::on_hit {
namespace {

Json::Value vanillaItems;
std::unordered_map<ActorRuntimeID, uint64> readyAt;
uint64 lastSweep{};

void trigger(Actor& attacker, Actor& target, Json::Value const& config) {
    auto const now = attacker.getLevel().getCurrentTick().tickID;
    if (now < lastSweep) readyAt.clear();
    if (now - lastSweep >= 200) {
        std::erase_if(readyAt, [now](auto const& entry) { return entry.second <= now; });
        lastSweep = now;
    }
    auto const id = attacker.getRuntimeID();
    if (auto it = readyAt.find(id); it != readyAt.end() && now < it->second) return;
    auto const& cooldown = config["cooldown"];
    if (cooldown.isInt() && cooldown.asInt(0) > 0) readyAt[id] = now + cooldown.asInt(0);

    auto const& effects = config["effects"];
    if (effects.isArray()) {
        for (unsigned i = 0; i < effects.size(); ++i) {
            auto const& entry = effects[i];
            if (!entry.isObject() || !entry["effect"].isString() || !entry["duration"].isInt()) continue;
            auto name = entry["effect"].asString("");
            if (name.starts_with("minecraft:")) name.erase(0, 10);
            int const duration = entry["duration"].asInt(0);
            int const amplifier = entry["amplifier"].isInt() ? entry["amplifier"].asInt(0) : 0;
            if (duration <= 0 || amplifier < 0 || amplifier > 255) continue;
            if (auto const* type = MobEffect::getByName(name)) {
                MobEffectInstance effect(type->mId, EffectDuration{duration});
                effect.mAmplifier = amplifier;
                target.addEffect(effect);
            }
        }
    }
    item_effects::playAnimation(attacker, config["animation"], "controller.animation.lynx.on_hit");
    item_effects::spawnParticles(target, config["particles"]);
    item_effects::playSound(target, config["sound"]);
}

LL_TYPE_INSTANCE_HOOK(
    MeleeHit, ll::memory::HookPriority::Normal, Actor, &Actor::hurt,
    ActorHurtResult, ActorDamageSource const& source, float damage, HurtParameters const& parameters
) {
    using Cause = SharedTypes::Legacy::ActorDamageCause;
    if ((source.mCause != Cause::EntityAttack && source.mCause != Cause::MaceSmash)
        || !source.isEntitySource() || source.isChildEntitySource() || !isServerActor(*this))
        return origin(source, damage, parameters);
    auto* attacker = getLevel().fetchEntity(source.getDamagingEntityUniqueID(), false);
    if (!attacker || attacker->getCarriedItem().isNull()) return origin(source, damage, parameters);
    // 在原版扣耐久或换手前，记住造成这次伤害的物品配置。
    auto const name = attacker->getCarriedItem().getTypeName();
    auto const view = lookup(ResourceKind::Item, name);
    auto const* config = view.find("lynx:on_hit");
    if (name.starts_with("minecraft:") && vanillaItems.isMember(name)) config = &std::as_const(vanillaItems)[name];
    auto result = origin(source, damage, parameters);
    if (config && config->isObject() && result.mType == ActorHurtResult::Type::DamageProcessed
        && result.mDamageAmount->value_or(0) > 0 && isAlive()) trigger(*attacker, *this, *config);
    return result;
}
} // namespace

void loadOverrides() {
    auto path = Entry::getInstance().getSelf().getConfigDir() / "item_on_hit.json";
    if (std::ifstream file{path}; file) {
        std::string data{std::istreambuf_iterator<char>{file}, {}};
        Json::Value root;
        if (Json::Reader{}.parse(data, root, false) && root.isObject()) vanillaItems = std::move(root);
        else logger.warn(tr("components.on_hit_invalid"));
    }
}

bool install() {
#ifdef LL_PLAT_S
    loadOverrides();
#endif
    return MeleeHit::hook() >= 0;
}

void resetWorld() {
    readyAt.clear();
    lastSweep = 0;
    vanillaItems = Json::Value{};
}

void stop() {
    MeleeHit::unhook();
    resetWorld();
}
} // namespace my_mod::components::on_hit
