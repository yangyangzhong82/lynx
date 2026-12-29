#pragma once

#include <cmath>
#include <string>
#include <unordered_map>

namespace my_mod::elytra {
struct FlightSpeed {
    float horizontal{1.0f};
    float descent{1.0f};
};

struct WingSettings {
    FlightSpeed speed;
    unsigned durabilityInterval{20};
};

using SpeedTable = std::unordered_map<std::string, FlightSpeed>;

inline float multiplier(float value) {
    return std::isfinite(value) && value > 0 && value <= 4 ? value : 1.0f;
}
} // namespace my_mod::elytra
