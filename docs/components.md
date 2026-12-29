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
