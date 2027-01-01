#pragma once
class Player;

namespace my_mod::components::gear {
bool install();
void resetWorld();
void stop();
void tick(Player& player);
void leave(Player& player);
} // namespace my_mod::components::gear
