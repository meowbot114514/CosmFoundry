# 阶段 0 存档样本

| 文件 | 格式与场景 | SHA-256 |
| --- | --- | --- |
| `WorldSchema1.sav` | schema 1 单船兼容字段、二级装配配方、1234.5 s、Foundry-1 停泊轨道、137 kg 燃料 | `D58FDFB68CAE538E660A6664F70C1F61B490F7BDB0333001E7710E8E28118A6C` |
| `WorldSchema2.sav` | schema 2 多船字段、两艘独立飞船、1234.5 s、Foundry-1 停泊轨道、83 kg 与 41 kg 燃料 | `EC0C681BC74412DF72396D700593DB71755CE1AA385F869A31A86FA655D98B1A` |

样本使用 `v0.2.0` 的存档结构与 UE 5.8.4 的 `SaveGameToMemory` 序列化。后续测试按原字节读取，由游戏加载器应用到临时世界。参见 [阶段 0 游戏行为基线](../../Stage0Baseline.md)。

`CraftSchema1.json` 是使用原版部件 ID 的两级旧配方，用于验证 VAB 对部件 ID、连接、分级和变换的往返兼容。
