#pragma once

#include "mc/deps/shared_types/legacy/actor/ArmorSlot.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/effect/MobEffectIds.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"

namespace my_mod::elytra {
inline constexpr auto chestSlot = SharedTypes::Legacy::ArmorSlot::Torso;

inline bool hasDurability(ItemStackBase const& chest) {
    return chest.mItem && chest.getDamageValue() < chest.mItem->getMaxDamage() - 1;
}

inline bool canGlide(Player& player) {
    return player.isAlive() && !player.isOnGround() && !player.isInWater() && !player.getVehicle()
        && !player.isFlying() && !player.isSpectator() && !player.isSleeping()
        && !player.getEffect(static_cast<unsigned>(MobEffectIds::Levitation));
}
} // namespace my_mod::elytra
