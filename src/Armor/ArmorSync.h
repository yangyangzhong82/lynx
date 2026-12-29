#pragma once

#include <string>
#include <unordered_map>

namespace my_mod::armor {
struct Attributes {
    // 负值表示组件未声明，零值表示显式覆盖。
    int toughness{-1};
    float resistance{-1};
};
using Table = std::unordered_map<std::string, Attributes>;
bool enable();
void disable();
} // namespace my_mod::armor
