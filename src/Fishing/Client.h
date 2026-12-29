#pragma once
class LocalPlayer;
namespace my_mod::fishing {
bool enable();
void disable();
void tick(LocalPlayer& player);
}
