#pragma once
#include "Elytra/WingSettings.h"
#include <optional>

class ItemStackBase;
class Player;
namespace my_mod::gear { struct Impulse; }

namespace my_mod::elytra {
std::optional<FlightSpeed> remoteSpeed(ItemStackBase const& chest);
bool receiveHostImpulse(Player& player, gear::Impulse const& motion);
bool advanceHostBoost(Player& player, gear::Impulse& motion);
bool enablePrediction();
void disablePrediction();
}
