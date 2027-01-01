#pragma once

#include "Armor/ArmorSync.h"
#include "mc/deps/json/Value.h"
#include <memory>
#include <optional>
#include <string_view>
#include "Elytra/WingSettings.h"

class Actor;

namespace my_mod::components {

enum class ResourceKind { Entity, Item, Block };

// 视图持有对应文档，重载时已取得的字段指针在视图销毁前仍然有效。
class ComponentView {
public:
    ComponentView() = default;
    [[nodiscard]] bool has(std::string_view name) const;
    [[nodiscard]] Json::Value const* find(std::string_view name) const &;
    Json::Value const* find(std::string_view) const && = delete;

private:
    friend ComponentView lookup(ResourceKind, std::string_view);
    friend armor::Table armorDefinitions();
    explicit ComponentView(std::shared_ptr<Json::Value const> fields) : mFields(std::move(fields)) {}
    std::shared_ptr<Json::Value const> mFields;
};

[[nodiscard]] ComponentView lookup(ResourceKind kind, std::string_view identifier);
[[nodiscard]] armor::Table armorDefinitions();
[[nodiscard]] my_mod::elytra::SpeedTable elytraDefinitions();
[[nodiscard]] my_mod::elytra::WingSettings readWing(Json::Value const& wing);
[[nodiscard]] armor::Attributes readArmor(ComponentView const& fields);

#ifdef LL_PLAT_C
bool isServerActor(Actor const& actor);
bool hasLocalWorld();
#else
inline constexpr bool isServerActor(Actor const&) { return true; }
bool reload();
#endif
bool install();
void stop();

} // namespace my_mod::components
