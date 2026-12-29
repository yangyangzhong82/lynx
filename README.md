# Lynx

基于 LeviLamina（26.60.*）的基岩版自定义物品组件模组，包含服务端 `lynx` 与客户端 `lynx_client`。

在行为包物品 JSON 的 `minecraft:item` 下添加 `"lynx:components"` 即可启用组件，服务端会在原版解析前自动读取并剥离扩展字段。

## 安装与配置

1. **服务端**：将 `lynx` 放入 BDS 模组目录。
2. **客户端**：将 `lynx_client` 放入客户端模组目录（鞘翅滑翔、火箭推进、抓钩牵引必需；图腾自定义弹屏、鱼竿自定义鱼线/浮标、护甲原生属性提示可选）。
4. **模组配置**：首次启动生成 `config.jsonc`：
   ```jsonc
   { "version": 1, "logLevel": "Info", "language": "zh_CN" }
   ```
5. **重载说明**：修改行为包 JSON 或配置文件后需重启服务端；护甲属性修改后需重新穿戴。

## 组件目录

详细字段、默认值与示例见 **[组件使用说明书](docs/components.md)**。

| 组件 | 作用 | 客户端要求 | 示例 |
| --- | --- | --- | --- |
| `lynx:death_protection` | 自定义不死图腾 | 可选（自定义弹屏图标） | [jade_totem.json](addons/LynxCombat/LynxCombat_BP/items/jade_totem.json) |
| `lynx:on_hit` | 近战命中附加效果 | 无 | — |
| `lynx:smash_attack` | 重锤下落增伤与冲击波 | 无 | [smash_mace.json](addons/LynxCombat/LynxCombat_BP/items/smash_mace.json) |
| `lynx:armor_toughness` | 盔甲韧性 | 可选（未装时写 Lore） | [tough_chest.json](addons/LynxCombat/LynxCombat_BP/items/tough_chest.json) |
| `lynx:knockback_resistance` | 击退抗性 | 可选（未装时写 Lore） | [resist_chest.json](addons/LynxCombat/LynxCombat_BP/items/resist_chest.json) |
| `lynx:elytra` | 自定义鞘翅滑翔 | **必需** | [jade_wings.json](addons/LynxCombat/LynxCombat_BP/items/jade_wings.json) |
| `lynx:disguise` | 头部伪装面具 | 无 | [veil_mask.json](addons/LynxCombat/LynxCombat_BP/items/veil_mask.json) |
| `lynx:firework_boost` | 鞘翅推进火箭 | **必需**（否则易回弹） | [jade_rocket.json](addons/LynxCombat/LynxCombat_BP/items/jade_rocket.json) |
| `lynx:fishing_rod` | 自定义鱼竿与战利品表 | 可选（自定义浮标/鱼线） | [river_rod.json](addons/LynxCombat/LynxCombat_BP/items/river_rod.json) |
| `lynx:grappling_hook` | 抓钩牵引与拉取实体 | **必需**（牵引玩家时） | [jade_hook.json](addons/LynxCombat/LynxCombat_BP/items/jade_hook.json) |

## 构建

```bash
xmake f -m release --target_type=server && xmake   # 服务端 -> bin/lynx
xmake f -m release --target_type=client && xmake   # 客户端 -> bin/lynx_client
```

## 其他文档

- [组件使用说明书](docs/components.md)
- [LynxCombat 测试包](addons/LynxCombat/README.md)
- [鱼竿与客户端绘线](docs/fishing-client.md)
- [数据驱动扩展架构](docs/data-driven-components-architecture.md)
- [护甲同步研究](docs/client-armor-sync-research.md)
