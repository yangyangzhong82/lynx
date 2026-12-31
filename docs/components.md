# Lynx 组件使用说明书

所有组件写在行为包物品 JSON 的 `minecraft:item` → `"lynx:components"` 下。时间单位均为 tick（20 tick ≈ 1 秒）。

```json
{
  "format_version": "1.21.80",
  "minecraft:item": {
    "description": { "identifier": "example:item" },
    "components": {},
    "lynx:components": {
      "lynx:组件名": {}
    }
  }
}
```

## 通用格式

- **`animation`**：填动画 ID 字符串，或 `{ "id": "...", "blend_out_time": 0.15, "stop_expression": "query.any_animation_finished" }`。
- **`particles`**：字符串或对象数组，如 `["minecraft:basic_flame_particle", { "id": "lynx_test:jade_burst", "offset": [0, 1, 0] }]`。`offset` 为 `[x, y, z]` 格偏移，默认 `[0, 0, 0]`。
- **`sound`**：填音效名字符串，或 `{ "id": "...", "volume": 1.0, "pitch": 1.0 }`。
- **`effects`**：数组，每项 `{ "effect": "regeneration", "duration": 200, "amplifier": 1 }`（`duration > 0`，`amplifier` `0~255`）。

---

## 1. `lynx:death_protection`（不死图腾）

受到普通致死伤害时触发（虚空与自毁除外），按原版图腾 → 主手 → 副手顺序判定。支持副手需配原版 `"minecraft:allow_off_hand": true`。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `health` | `1` | 触发后生命值，范围 `[1, 最大生命]` |
| `consume` | `true` | 是否消耗 1 个物品 |
| `clear_effects` | `true` | 触发前清除现有状态效果 |
| `effects` | 再生 II 45s、吸收 II 5s、抗火 I 40s | 状态效果数组，`[]` 表示不添加 |
| `show_totem` | `true` | 是否广播原版图腾弹屏与自带粒子 |
| `popup_item` | 原版图腾 | 仅客户端。自定义弹屏显示的已注册物品 ID |
| `animation` | 无 | 触发者动画 |
| `particles` | `[]` | 触发者位置额外粒子 |
| `sound` | `true` | `true` 原版音效、`false` 静音、或填音效配置 |

```json
"lynx:death_protection": {
  "health": 10,
  "popup_item": "lynx_test:jade_totem",
  "effects": [{ "effect": "regeneration", "duration": 200, "amplifier": 1 }]
}
```

---

## 2. `lynx:on_hit`（近战命中效果）

直接近战攻击（含重锤，不含弹射物）造成实际伤害且目标存活时触发。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `cooldown` | `0` | 攻击者冷却（tick），`<= 0` 无冷却 |
| `effects` | `[]` | 施加给目标的效果数组 |
| `animation` | 无 | 攻击者动画 |
| `particles` | `[]` | 目标位置粒子 |
| `sound` | 无 | 目标位置音效 |

```json
"lynx:on_hit": {
  "cooldown": 60,
  "effects": [{ "effect": "slowness", "duration": 40, "amplifier": 0 }]
}
```

**原版物品覆写**：在 `config.jsonc` 同目录新建 `item_on_hit.json` 并重启服务端（优先于行为包）：

```json
{
  "minecraft:mace": {
    "cooldown": 60,
    "effects": [{ "effect": "slowness", "duration": 40, "amplifier": 0 }]
  }
}
```

---

## 3. `lynx:smash_attack`（重锤重击）

非滑翔时下落距离严格大于 `min_fall_distance` 触发增伤（前 3 格 × `first_3`，3~8 格 × `next_5`，8 格以上 × `after_8`）。仅额外伤害 `> 0` 且命中时触发冲击波与特效。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `min_fall_distance` | `1.5` | 最小触发下落格数 |
| `first_3` / `next_5` / `after_8` | `4` / `2` / `1` | 分段每格额外伤害 |
| `max_bonus_damage` | 无上限 | 额外伤害上限 |
| `reset_fall_distance` | `true` | 命中后清零下落距离 |
| `shockwave` | 关闭 | 传 `{}` 启用范围击退：`radius`(2.5)、`strength`(1.5)、`vertical`(0.6) |
| `animation` | 无 | 攻击者动画 |
| `particles` | `[]` | 目标脚底粒子 |
| `sound` / `air_sound` / `heavy_sound` | 无 | 默认音效 / 命中空中目标音效 / 超过 `heavy_fall_distance` 命中地面音效 |
| `heavy_fall_distance` | `5` | 触发 `heavy_sound` 的最小下落格数 |

```json
"lynx:smash_attack": {
  "max_bonus_damage": 40,
  "shockwave": { "radius": 3, "strength": 1.5, "vertical": 0.6 },
  "sound": "mace.smash_ground",
  "air_sound": "mace.smash_air"
}
```

---

## 4. `lynx:armor_toughness`（盔甲韧性）

需配合 `minecraft:wearable`。装有 `lynx_client` 时显示原版提示框；未装时服务端自动写 Lore。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `value` | 不生效 | 非负整数韧性值 |

```json
"lynx:armor_toughness": { "value": 20 }
```

---

## 5. `lynx:knockback_resistance`（击退抗性）

需配合 `minecraft:wearable`。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `value` | 不生效 | 抗性值 `0.0 ~ 1.0`（超过 `1.0` 按 `1.0` 计） |

```json
"lynx:knockback_resistance": { "value": 1.0 }
```

---

## 6. `lynx:elytra`（自定义鞘翅）

**需两端同时安装**。需配合 `minecraft:wearable`（`slot.armor.chest`）与 `minecraft:durability`。下落按跳跃键展开。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `horizontal_speed_multiplier` | `1.0` | 水平滑翔倍率，范围 `(0, 4]` |
| `descent_speed_multiplier` | `1.0` | 下沉速度倍率，范围 `(0, 4]` |
| `durability_interval_ticks` | `20` | 每滑翔多少 tick 尝试扣 1 点耐久（正整数） |

```json
"lynx:elytra": {
  "horizontal_speed_multiplier": 1.5,
  "descent_speed_multiplier": 0.8,
  "durability_interval_ticks": 40
}
```

---

## 7. `lynx:disguise`（伪装面具）

需配合 `minecraft:wearable`（`slot.armor.head`），戴在头槽时使指定生物无法锁敌或攻击佩戴者。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `ignore_targets` | `[]` | 忽略佩戴者的生物 ID 列表 |
| `break_on_attack` | `true` | 攻击目标后在原版仇恨记录期间被识破 |
| `detection_range_multiplier` | `0` | 侦测距离倍率 `[0, 1]`：`0` 全隐藏，`1` 不隐藏 |

```json
"lynx:disguise": {
  "ignore_targets": ["minecraft:enderman", "minecraft:zombie"],
  "break_on_attack": true,
  "detection_range_multiplier": 0
}
```

---

## 8. `lynx:firework_boost`（鞘翅推进火箭）

**推荐双端安装**。主手右键使用（需配 `minecraft:interact_button: true`），沿视线方向推进；勿与鱼竿/抓钩混在同一物品。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `duration` | `30` | 推进持续时间（`1~1200` tick），再次使用刷新 |
| `max_speed` | `2.0` | 速度上限（`0.05~8`） |
| `acceleration` | `1.0` | 每 tick 插值系数 `min(1, acceleration × 0.25)`（`0.01~4`） |
| `horizontal_multiplier` / `vertical_multiplier` | `1.0` / `1.0` | 水平 / 垂直方向目标速度倍率（`0~4`） |
| `require_gliding` | `true` | 是否仅滑翔时可用 |
| `allowed_elytra` | 不限制 | 限制胸甲必须穿戴的鞘翅 ID 数组 |
| `consume_item` | `true` | 是否消耗物品（创造模式不消耗） |
| `cooldown` | `10` | 冷却（tick） |
| `sound` / `particles` | 无 / `[]` | 触发音效与粒子 |

```json
"lynx:firework_boost": {
  "duration": 40,
  "acceleration": 1.5,
  "max_speed": 3.0,
  "allowed_elytra": ["example:jade_wings"],
  "sound": "firework.launch"
}
```

---

## 9. `lynx:fishing_rod`（自定义鱼竿）

主手右键抛竿，落水等待后在咬钩窗口内再次右键收线（需配 `minecraft:interact_button: true`、`minecraft:max_stack_size: 1`；可配 `minecraft:enchantable` 的 `fishing_rod` 槽支持海之眷顾）。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `max_distance` | `24` | 最大线长（`1~96` 格） |
| `min_bite_ticks` / `max_bite_ticks` | `40` / `120` | 咬钩等待时间范围（`1~72000` tick） |
| `bite_window_ticks` | `30` | 允许收线的窗口时长（`1~72000` tick） |
| `cooldown` | `5` | 抛/收冷却（建议小于最短等待 + 窗口） |
| `durability_cost` | `1` | 成功收获扣除耐久 |
| `reel_speed` | `1.0` | 渔获飞向玩家的倍率（`0.1~4`） |
| `loot_table` | 无 | 行为包战利品表路径（如 `"loot_tables/fishing/river_rod.json"`），优先于 `loot` |
| `luck` | `0`（表）/ `1`（旧列表） | 额外幸运值（`0~100`）；`loot_table` 模式叠加玩家幸运与海之眷顾 |
| `loot` | `[cod]` | 未配 `loot_table` 时的简单列表：`[{ "item": "minecraft:cod", "weight": 60, "treasure": false }]` |
| `cast_particle` / `wait_particle` / `bite_particle` | 水花 / 气泡 / 水花 | 落水、等待、咬钩粒子 ID，填 `""` 关闭 |
| `sound` / `bite_sound` / `particles` | 无 | 抛收音效 / 咬钩音效 / 玩家粒子 |
| `hook_effect` / `line_effect` | `lynx:jade_float` / `lynx:silk_line` | 仅客户端。资源包自定义浮标与鱼线粒子 ID |

```json
"lynx:fishing_rod": {
  "max_distance": 24,
  "min_bite_ticks": 40,
  "max_bite_ticks": 100,
  "bite_window_ticks": 35,
  "loot_table": "loot_tables/fishing/river_rod.json",
  "sound": "random.bow",
  "bite_sound": "random.splash"
}
```

---

## 10. `lynx:grappling_hook`（抓钩）

**牵引玩家时推荐双端安装**。主手右键朝准星发射（需配 `minecraft:interact_button: true`）：命中方块拉自己（潜行不触发、途中潜行或锚点消失自动松钩），命中可攻击实体拉目标。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `max_distance` | `40` | 最大距离（`1~96` 格） |
| `pull_speed` | `1.5` | 牵引速度（`0.1~8`） |
| `pull_player` / `pull_entity` | `true` / `true` | 是否允许拉自己 / 拉实体 |
| `allow_swing` | `false` | `false` 直线牵引，`true` 保留切向惯性摆荡 |
| `cancel_fall_damage` | `true` | 牵引期间清零下落距离 |
| `duration` | `30` | 牵引最长持续时间（`1~1200` tick） |
| `cooldown` | `20` | 冷却（tick） |
| `durability_cost` | `1` | 每次触发扣除耐久 |
| `sound` / `particles` | 无 / `[]` | 触发音效与粒子 |

```json
"lynx:grappling_hook": {
  "max_distance": 40,
  "pull_speed": 1.5,
  "allow_swing": true,
  "cancel_fall_damage": true,
  "sound": "random.bow"
}
```

---

## 11. `lynx:shield`（自定义盾牌）

主手或副手持盾并潜行，默认举盾 5 tick 后生效，两手都有盾时优先副手。举盾时立即应用移速和攻击限制，延迟结束后才可抵挡伤害。服务端根据攻击来源和玩家的水平朝向、俯仰角判定。剩余伤害继续参与原版伤害结算。

首次启动会在服务端模组配置目录生成 `shield.json`。修改该文件后重启服务端，删除 `minecraft:shield` 条目可恢复原版规则。自定义盾牌在行为包的 `minecraft:item` → `lynx:components` 下声明 `lynx:shield`，并在 `components` 内配置 `minecraft:allow_off_hand` 与 `minecraft:durability`。翡翠盾的[手持模型和举盾动作](../addons/LynxCombat/LynxCombat_RP/attachables/jade_shield.json)由资源包提供，无需额外客户端模组。

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `damage_reduction` | `1.0` | 格挡减伤比例 `[0, 1]`，受单次抵挡上限约束，`0` 不触发格挡 |
| `angle` | `180` | 面向攻击来源时可格挡的水平总角度 `[1, 360]` |
| `vertical_angle` | `180` | 以视线为中心的垂直总角度 `[1, 180]`，`180` 不限制上下方向 |
| `blocking_delay` | `5` | 举盾后等待的 tick 数 `[0, 72000]`，`0` 立即生效 |
| `movement_speed` | `0.3` | 相对普通行走速度的倍率 `[0, 1]`。按基础潜行速度 `0.3` 换算，迅捷潜行、药水等效果仍叠加 |
| `allow_attack` | `false` | 举盾期间是否允许玩家发起近战攻击 |
| `min_block_damage` | `0` | 触发格挡的最低来伤，低于该值时不减伤、不消耗耐久 |
| `max_block_damage` | `-1` | 每次最多挡掉的伤害点数，`-1` 不限，`0` 不触发格挡 |
| `durability_cost` | `1` | 每次成功格挡的固定耐久消耗 `[0, 32767]` |
| `durability_multiplier` | `0` | 每挡掉 1 点伤害额外消耗的耐久，额外部分向上取整。与固定消耗都为 `0` 时不损耗 |
| `knockback_resistance` | `1.0` | 抵消本次格挡所受击退的比例 `[0, 1]`，`1` 完全抵消 |
| `knockback` | `0.5` | 格挡近战攻击时推开攻击者的水平力度 `[0, 10]`，`0` 关闭 |
| `can_disable` | `true` | 允许具有破盾能力的近战攻击者使盾牌进入冷却 |
| `disable_duration` | `100` | 破盾冷却 tick 数 `[0, 72000]`，`0` 关闭。原版盾和自定义盾共用冷却，结束后重新计算举盾延迟 |

原版盾和自定义盾使用同一套字段。旧配置缺少的字段按表中默认值处理。实际抵挡量为来伤乘以 `damage_reduction`，再应用 `max_block_damage` 上限。耐久消耗为 `durability_cost + ceil(实际抵挡量 × durability_multiplier)`。

下面的盾牌受到 10 点伤害时，按比例可挡 8 点，上限为 6 点，因此剩余 4 点进入原版结算，消耗 `1 + ceil(6 × 0.25) = 3` 点耐久。

```json
"lynx:shield": {
  "damage_reduction": 0.8,
  "angle": 140,
  "vertical_angle": 100,
  "blocking_delay": 3,
  "movement_speed": 0.5,
  "allow_attack": false,
  "min_block_damage": 2,
  "max_block_damage": 6,
  "durability_cost": 1,
  "durability_multiplier": 0.25,
  "knockback_resistance": 0.8,
  "knockback": 0.6,
  "can_disable": true,
  "disable_duration": 60
}
```

原版盾牌数值覆写示例：

```json
{
  "minecraft:shield": {
    "damage_reduction": 0.75,
    "angle": 160,
    "durability_cost": 2
  }
}
```
