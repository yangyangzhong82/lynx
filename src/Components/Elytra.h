#pragma once
#include "Elytra/WingSettings.h"
#include <optional>

class Player;
class ItemStackBase;

namespace my_mod::components::elytra {
bool install();
void resetWorld();
#ifdef LL_PLAT_C
std::optional<my_mod::elytra::FlightSpeed> wingSpeed(ItemStackBase const& chest);
void trackLocal(Player const& player, my_mod::elytra::FlightSpeed speed = {});
void resetMotion();
#endif
void stop();
}
