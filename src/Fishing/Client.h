#pragma once
class LocalPlayer;
namespace my_mod::fishing {
struct Visual;
bool receiveVisual(Visual const& visual);
bool enable();
void disable();
void tick(LocalPlayer& player);
}
