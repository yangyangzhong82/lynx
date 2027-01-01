# Lynx

基于 LeviLamina（26.60.*）的基岩版自定义物品组件模组，包含服务端 `lynx` 与客户端 `lynx_client`。

在行为包物品 JSON 的 `minecraft:item` 下添加 `"lynx:components"` 即可启用组件。单人存档和独立服务端共用同一份行为包和组件规则。

## 安装与配置

1. **单人存档**使用客户端 LeviLamina，安装整个 `bin/lynx_client` 目录。在存档中启用行为包和配套资源包。单人游戏的内置服务端负责结算全部 11 个组件，无需单独运行 BDS。
2. **独立服务器**将 `bin/lynx` 放入 BDS 模组目录。连接独立服务器时，组件规则以服务器为准。客户端扩展需求见下表。
3. 首次启动在对应模组配置目录生成 `shield.json` 和 `config.jsonc`。默认主配置如下。
   ```jsonc
   { "version": 1, "logLevel": "Info", "language": "zh_CN" }
   ```
4. 修改单人存档行为包后退出并重新进入存档。修改模组配置后重启客户端或独立服务器。护甲属性修改后需重新穿戴。

## 组件目录

**单机只需安装 `lynx_client`，11 个组件都能在自己的存档中使用。** 连接独立服务器（BDS）时，服务器需要安装 `lynx` 并配置对应规则。玩家单独安装 `lynx_client` 无法给远程世界添加组件或修改服务器数值。

下表的“未安装”仅指玩家未安装 `lynx_client`，假定已加载所需的资源包。自定义模型、贴图、粒子和音效都需要对应资源。

| 组件 | 单机 | 连接 BDS 时客户端模组的作用 | 未安装时的表现 | 示例 |
| --- | --- | --- | --- | --- |
| `lynx:death_protection`<br>不死图腾 | 支持 | 可选 · 显示 `popup_item` 指定的物品 | 仍能保命，弹屏使用原版图腾 | [jade_totem.json](addons/LynxCombat/LynxCombat_BP/items/jade_totem.json) |
| `lynx:on_hit`<br>近战命中效果 | 支持 | 无需 · 游戏按服务器通知播放特效 | 命中效果和冷却照常结算 | — |
| `lynx:smash_attack`<br>重锤重击 | 支持 | 无需 · 游戏显示重击和击退结果 | 下落增伤和冲击波照常结算 | [smash_mace.json](addons/LynxCombat/LynxCombat_BP/items/smash_mace.json) |
| `lynx:armor_toughness`<br>盔甲韧性 | 支持 | 可选 · 原版属性提示框显示韧性 | 正值以物品描述（Lore）显示 | [tough_chest.json](addons/LynxCombat/LynxCombat_BP/items/tough_chest.json) |
| `lynx:knockback_resistance`<br>击退抗性 | 支持 | 可选 · 原版属性提示框显示抗性 | 正值以物品描述（Lore）显示 | [resist_chest.json](addons/LynxCombat/LynxCombat_BP/items/resist_chest.json) |
| `lynx:elytra`<br>自定义鞘翅 | 支持 | **需要** · 下落起飞和滑翔速度预测 | 缺少自定义起飞和倍率预测，无法保证正常滑翔 | [jade_wings.json](addons/LynxCombat/LynxCombat_BP/items/jade_wings.json) |
| `lynx:disguise`<br>伪装面具 | 支持 | 无需 · 生物由服务器控制 | 伪装和识破规则照常生效 | [veil_mask.json](addons/LynxCombat/LynxCombat_BP/items/veil_mask.json) |
| `lynx:firework_boost`<br>推进火箭 | 支持 | **推荐** · 按视角连续预测推进 | 服务器逐刻推送速度，可能回弹。搭配自定义鞘翅还需满足起飞条件 | [jade_rocket.json](addons/LynxCombat/LynxCombat_BP/items/jade_rocket.json) |
| `lynx:fishing_rod`<br>自定义鱼竿 | 支持 | 可选 · 绘制自定义浮标和鱼线 | 显示原版鱼钩，咬钩和渔获照常结算 | [river_rod.json](addons/LynxCombat/LynxCombat_BP/items/river_rod.json) |
| `lynx:grappling_hook`<br>抓钩 | 支持 | **推荐** · 预测自身牵引和摆荡 | 拉自己时由服务器推送速度，可能回弹。拉目标不受影响 | [jade_hook.json](addons/LynxCombat/LynxCombat_BP/items/jade_hook.json) |
| `lynx:shield`<br>自定义盾牌 | 支持 | 无需 · 翡翠盾模型和动作由资源包提供 | 格挡、减伤、耐久和破盾由服务器结算 | [jade_shield.json](addons/LynxCombat/LynxCombat_BP/items/jade_shield.json) |

查看[客户端能力与配置位置](docs/components.md#客户端能力与配置位置)，或在[组件使用说明书](docs/components.md)中按组件名查找字段、默认值和示例。

## 构建

```bash
xmake f -m release --target_type=server && xmake   # 服务端 -> bin/lynx
xmake f -m release --target_type=client && xmake   # 客户端 -> bin/lynx_client
```

