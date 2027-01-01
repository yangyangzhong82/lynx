#include "Components/Components.h"
#include "Components/ItemCombat.h"
#include "Components/OnHit.h"
#include "Components/Elytra.h"
#include "Components/FieldGear.h"
#include "Components/Shield.h"

#include "mod/Global.h"
#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/json/FastWriter.h"
#include "mc/deps/json/Reader.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/PackInstance.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/world/level/Level.h"
#include "ll/api/memory/Hook.h"
#ifdef LL_PLAT_C
#include "mc/world/actor/Actor.h"
#include <atomic>
#endif
#include <algorithm>
#include <cmath>
#include <utility>
#include <mutex>
#include <string>
#include <unordered_map>

namespace my_mod::components {
namespace {

// 补读时保留原始文本，避免预处理先剥离组件。
thread_local std::string* readingItem = nullptr;
#ifdef LL_PLAT_C
std::atomic<Level*> localWorld{};
#endif

struct Store {
    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<Json::Value const>> values;
    bool installed = false;
};

Store& store() {
    static Store value;
    return value;
}

std::string kindName(ResourceKind kind) {
    switch (kind) {
    case ResourceKind::Entity: return "entity";
    case ResourceKind::Item: return "item";
    case ResourceKind::Block: return "block";
    }
    return "unknown";
}

std::string makeKey(ResourceKind kind, std::string_view identifier) {
    std::string key = kindName(kind);
    key.push_back('\0');
    key.append(identifier);
    return key;
}

bool isJsonResource(std::string_view path) {
    return path.size() >= 5 && path.ends_with(".json");
}

struct DocumentInfo {
    ResourceKind kind;
    Json::Value* document;
    std::string identifier;
};

std::optional<DocumentInfo> findDocument(Json::Value& root) {
    struct Candidate {
        char const* key;
        ResourceKind kind;
    };
    for (auto const& candidate : {
             Candidate{"minecraft:entity", ResourceKind::Entity},
             Candidate{"minecraft:item", ResourceKind::Item},
             Candidate{"minecraft:block", ResourceKind::Block},
         }) {
        if (!root.isMember(candidate.key) || !root[candidate.key].isObject()) continue;
        auto& document = root[candidate.key];
        auto const& description = document["description"];
        if (!description.isObject() || !description["identifier"].isString()) continue;
        auto identifier = description["identifier"].asString("");
        if (identifier.empty()) continue;
        return DocumentInfo{candidate.kind, &document, std::move(identifier)};
    }
    return std::nullopt;
}

void capture(Json::Value& root, std::string_view path, std::string& stream) {
    auto document = findDocument(root);
    if (!document) return;

    auto& fields = (*document->document)["lynx:components"];
    if (!fields.isObject()) return;

#ifdef LL_PLAT_S
    auto fieldCopy = std::make_shared<Json::Value const>(fields);
    {
        auto& current = store();
        std::scoped_lock lock(current.mutex);
        current.values[makeKey(document->kind, document->identifier)] = std::move(fieldCopy);
    }
#endif

    // 扩展字段不交给原版解析器，避免未知字段影响原版资源加载。
    document->document->removeMember("lynx:components");

    Json::FastWriter writer;
    stream = writer.write(root);
    logger.debug("Captured custom components from {} [{}]", path, document->identifier);
}

LL_TYPE_INSTANCE_HOOK(
    CustomComponentsResourceHook,
    ll::memory::HookPriority::Normal,
    ResourcePack,
    &ResourcePack::getResource,
    bool,
    ::Core::PathView const& resourceName,
    std::string& resourceStream,
    int subpackIndex
) {
    auto result = origin(resourceName, resourceStream, subpackIndex);
    if (!result || readingItem == &resourceStream || !isJsonResource(resourceName.getUtf8StringView())
        || resourceStream.find("lynx:components") == std::string::npos) return result;

    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(resourceStream, root, false) || !root.isObject()) return result;
    capture(root, resourceName.getUtf8StringView(), resourceStream);
    return result;
}

} // namespace

bool ComponentView::has(std::string_view name) const {
    return find(name) != nullptr;
}

Json::Value const* ComponentView::find(std::string_view name) const & {
    if (!mFields || !mFields->isObject()) return nullptr;
    auto const key = std::string(name);
    if (!mFields->isMember(key)) return nullptr;
    return &(*mFields)[key];
}

ComponentView lookup(ResourceKind kind, std::string_view identifier) {
    auto& current = store();
    std::scoped_lock lock(current.mutex);
    auto const it = current.values.find(makeKey(kind, identifier));
    if (it == current.values.end()) return {};
    return ComponentView{it->second};
}

armor::Attributes readArmor(ComponentView const& fields) {
    armor::Attributes result;
    if (auto* def = fields.find("lynx:armor_toughness"); def && def->isObject()) {
        auto const& value = (*def)["value"];
        if (value.isInt() && value.asInt(0) >= 0) result.toughness = value.asInt(0);
    }
    if (auto* def = fields.find("lynx:knockback_resistance"); def && def->isObject()) {
        auto const& value = (*def)["value"];
        if (value.isNumeric()) {
            float raw = static_cast<float>(value.asDouble(-1));
            if (std::isfinite(raw) && raw >= 0) result.resistance = std::min(raw, 1.0f);
        }
    }
    return result;
}

armor::Table armorDefinitions() {
    constexpr std::string_view prefix("item\0", 5);
    armor::Table result;
    auto& current = store();
    std::scoped_lock lock(current.mutex);
    for (auto const& [key, fields] : current.values) {
        if (!key.starts_with(prefix)) continue;
        auto values = readArmor(ComponentView{fields});
        if (values.toughness >= 0 || values.resistance >= 0) result.emplace(key.substr(prefix.size()), values);
    }
    return result;
}

my_mod::elytra::WingSettings readWing(Json::Value const& wing) {
    my_mod::elytra::WingSettings settings;
    auto speed = [&](char const* key) {
        auto const& value = wing[key];
        return value.isNumeric() ? my_mod::elytra::multiplier(static_cast<float>(value.asDouble(1))) : 1.0f;
    };
    settings.speed = {speed("horizontal_speed_multiplier"), speed("descent_speed_multiplier")};
    auto const& interval = wing["durability_interval_ticks"];
    if (interval.isInt() && interval.asInt(0) > 0) settings.durabilityInterval = interval.asInt(0);
    return settings;
}

my_mod::elytra::SpeedTable elytraDefinitions() {
    constexpr std::string_view prefix("item\0", 5);
    my_mod::elytra::SpeedTable result;
    auto& current = store();
    std::scoped_lock lock(current.mutex);
    for (auto const& [key, fields] : current.values) {
        if (!key.starts_with(prefix)) continue;
        auto const& wing = (*fields)["lynx:elytra"];
        if (wing.isObject()) result.emplace(key.substr(prefix.size()), readWing(wing).speed);
    }
    result.erase("minecraft:elytra");
    return result;
}

static bool loadItems(ResourcePackManager* manager) {
    if (!manager) return false;

    // 补入首次读取时漏掉的战斗物品，保留原版加载时已捕获的定义。
    manager->iteratePacks([](PackInstance const& pack) {
        if (pack.mPack->mImpl->mIsBaseGamePack) return;
        pack.mPack->forEachIn(Core::Path("items"), [&](Core::Path const& path) {
            if (!isJsonResource(path.getUtf8StringView())) return;
            std::string text;
            readingItem = &text;
            bool const read = pack.getResource(path, text);
            readingItem = nullptr;
            if (!read || text.find("lynx:components") == std::string::npos) return;
            Json::Value root;
            if (!Json::Reader{}.parse(text, root, false) || !root.isObject()) return;
            auto const doc = findDocument(root);
            if (!doc || doc->kind != ResourceKind::Item) return;
            auto const& components = std::as_const(*doc->document)["lynx:components"];
            if (!components.isObject()) return;
            if (!components["lynx:smash_attack"].isObject() && !components["lynx:armor_toughness"].isObject()
                && !components["lynx:knockback_resistance"].isObject()
                && !components["lynx:death_protection"].isObject() && !components["lynx:on_hit"].isObject()
                && !components["lynx:elytra"].isObject() && !components["lynx:disguise"].isObject()
                && !components["lynx:firework_boost"].isObject() && !components["lynx:fishing_rod"].isObject()
                && !components["lynx:grappling_hook"].isObject() && !components["lynx:shield"].isObject()) return;
            auto& current = store();
            std::scoped_lock lock(current.mutex);
            auto const key = makeKey(ResourceKind::Item, doc->identifier);
            if (!current.values.contains(key)) {
                current.values.emplace(key, std::make_shared<Json::Value const>(components));
            }
        }, pack.mSubpackIndex, true);
    });

    auto& current = store();
    std::scoped_lock lock(current.mutex);
    auto countItems = [&](char const* component) {
        return std::count_if(current.values.begin(), current.values.end(), [&](auto const& entry) {
            return entry.first.starts_with(std::string_view("item\0", 5)) && (*entry.second)[component].isObject();
        });
    };
    logger.info(tr("components.smash_loaded", countItems("lynx:smash_attack")));
    logger.info(tr("components.toughness_loaded", countItems("lynx:armor_toughness")));
    logger.info(tr("components.shield_loaded", countItems("lynx:shield")));
    logger.info(tr("components.totem_loaded", countItems("lynx:death_protection")));
    return current.installed;
}

#ifdef LL_PLAT_C
bool isServerActor(Actor const& actor) {
    auto* level = localWorld.load();
    return level && actor.mLevel == static_cast<ILevel*>(level);
}

bool hasLocalWorld() { return localWorld.load() != nullptr; }

namespace {
void resetWorld() {
    localWorld.store(nullptr);
    gear::resetWorld();
    shield::resetWorld();
    elytra::resetWorld();
    on_hit::resetWorld();
    auto& current = store();
    std::scoped_lock lock(current.mutex);
    current.values.clear();
}

// 客户端也会读取资源包预览和远程资源。只从内置服务端实际使用的行为包栈建立索引。
LL_TYPE_INSTANCE_HOOK(LocalWorldTick, ll::memory::HookPriority::Normal, Level, &Level::$tick, void) {
    if (!isClientSide() && localWorld.load() != this) {
        if (auto* manager = getServerResourcePackManager()) {
            resetWorld();
            on_hit::loadOverrides();
            if (loadItems(manager)) localWorld.store(this);
        }
    }
    origin();
}

LL_TYPE_INSTANCE_HOOK(LocalWorldLeave, ll::memory::HookPriority::Normal, Level, &Level::$dtor, void) {
    if (localWorld.load() == this) resetWorld();
    origin();
}
} // namespace
#else
bool reload() {
    auto level = ll::service::getLevel();
    return level && loadItems(level->getServerResourcePackManager());
}
#endif

bool install() {
    auto& current = store();
    std::scoped_lock lock(current.mutex);
    if (current.installed) return true;
    auto const result = CustomComponentsResourceHook::hook();
    if (result < 0) {
        logger.error(tr("components.hook_error", result));
        return false;
    }
    if (!combat::install()) {
        CustomComponentsResourceHook::unhook();
        logger.error(tr("components.combat_error"));
        return false;
    }
    if (!on_hit::install()) {
        combat::stop();
        CustomComponentsResourceHook::unhook();
        logger.error(tr("components.on_hit_error"));
        return false;
    }
    if (!elytra::install()) {
        on_hit::stop();
        combat::stop();
        CustomComponentsResourceHook::unhook();
        logger.error(tr("components.elytra_error"));
        return false;
    }
    if (!gear::install()) {
        elytra::stop();
        on_hit::stop();
        combat::stop();
        CustomComponentsResourceHook::unhook();
        logger.error(tr("components.gear_error"));
        return false;
    }
    if (!shield::install()) {
        gear::stop();
        elytra::stop();
        on_hit::stop();
        combat::stop();
        CustomComponentsResourceHook::unhook();
        logger.error(tr("components.shield_error"));
        return false;
    }
#ifdef LL_PLAT_C
    auto const leaveResult = LocalWorldLeave::hook();
    auto const worldResult = leaveResult < 0 ? leaveResult : LocalWorldTick::hook();
    if (worldResult < 0) {
        logger.error(tr("components.local_world_error", worldResult));
        if (leaveResult >= 0) LocalWorldLeave::unhook();
        shield::stop();
        gear::stop();
        elytra::stop();
        on_hit::stop();
        combat::stop();
        CustomComponentsResourceHook::unhook();
        return false;
    }
#endif
    current.installed = true;
    return true;
}

void stop() {
    combat::stop();
    auto& current = store();
    std::scoped_lock lock(current.mutex);
    if (current.installed) {
#ifdef LL_PLAT_C
        LocalWorldTick::unhook();
        LocalWorldLeave::unhook();
        localWorld.store(nullptr);
#endif
        gear::stop();
        shield::stop();
        elytra::stop();
        on_hit::stop();
        CustomComponentsResourceHook::unhook();
    }
    current.values.clear();
    current.installed = false;
}

} // namespace my_mod::components
