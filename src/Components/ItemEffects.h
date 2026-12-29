#pragma once

class Actor;
namespace Json {
class Value;
}

namespace my_mod::components::item_effects {
void playAnimation(Actor& actor, Json::Value const& animation, char const* controller);
void spawnParticles(Actor& actor, Json::Value const& particles);
void playSound(Actor& actor, Json::Value const& sound);
} // namespace my_mod::components::item_effects
