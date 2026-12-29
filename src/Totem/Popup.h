#pragma once

#include <bit>
#include <cstdint>

namespace my_mod::totem_popup {
// 激活事件自带一个整数。高位区分 Lynx 事件，低位是本次物品注册表的 short ID。
inline constexpr std::uint32_t marker = 0x4c590000;
constexpr int encode(short id) { return static_cast<int>(marker | static_cast<std::uint16_t>(id)); }
constexpr bool marked(int data) { return (static_cast<std::uint32_t>(data) & 0xffff0000u) == marker; }
constexpr short decode(int data) { return std::bit_cast<short>(static_cast<std::uint16_t>(data)); }

#ifdef LL_PLAT_C
bool enable();
void disable();
#endif
} // namespace my_mod::totem_popup
