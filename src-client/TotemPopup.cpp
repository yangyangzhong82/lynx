#include "Totem/Popup.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/multiplayer/ClientLevel.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/world/actor/ActorEvent.h"
#include "mc/world/level/Level.h"

namespace my_mod::totem_popup {
namespace {
bool installed{};

LL_TYPE_INSTANCE_HOOK(
    LocalActivation, ll::memory::HookPriority::Normal, LocalPlayer, &LocalPlayer::$handleEntityEvent,
    void, ActorEvent event, int data
) {
    if (event != ActorEvent::TalismanActivate || !marked(data)) return origin(event, data);
    // 先让原版设置计时、随机偏移和粒子，只替换独立的屏幕展示栈。
    origin(event, 0);
    auto* level = mClient.getLevel();
    if (!level) return;
    auto item = level->getItemRegistry().getItem(decode(data));
    if (item) mItemActivationItem->reinit(*item, 1, 0);
}
} // namespace

bool enable() { return installed || (installed = LocalActivation::hook() >= 0); }
void disable() {
    if (installed) LocalActivation::unhook();
    installed = false;
}
} // namespace my_mod::totem_popup
