# S7b 资源守恒与飞船资源行 · 2026-12-14

本文件记录 S7 的第二部分：容器总量与一致性工具、飞船调试 HUD 的资源行，以及分离/调拨/读档/时间加速四条路径的守恒证据。S7a 记录见 [通用资源容器](S7A_RESOURCES_2026-12-14.md)。

## 1. 实现

| 新增 | 说明 |
|---|---|
| `CosmResources::SumAmount` | 按类型汇总一组容器的量与容量（跳过非有限值） |
| `CosmResources::AreConsistent` | 全部容器有限、非负、不超容量且类型有效 |
| `AVessel::GetResourceContainers`（沿用） | 每级 LFO + 电总线 EC 的统一快照 |
| HUD `RESOURCES` 行（消息 411） | 逐级 `LFO 量/容量 (%)`、`EC 量/容量 (%)`，再附 `CHUTE 面积 OPEN/—`、`legs`、`shield %`；容器不一致时整行标红 |

存储仍是 `StageFuelKg` 与电总线；S7b 只保证“读得到、算得对、守恒可验证”，全容器化仍留待后续。

## 2. 守恒证据

`CosmFoundry.Vessel.ResourceConservation` 覆盖四条路径：

| 路径 | 断言 |
|---|---|
| 分离 | `parent + child` 的燃料与电量总量不变（5200 kg / 450 EC） |
| 调拨 | 不同船体拒绝转移（0 kg），且总量不变 |
| 容器 vs 旧字段 | LFO 合计 = `GetFuelKg`，EC 合计 = `GetChargeEC`；容器全部一致 |
| 时间加速 | 600 s 电总线结算只扣待机负载（450 → 447.6 EC），不凭空消耗燃料，电量不超容量 |
| 读档（阶段恢复） | `RestoreStageFuelState` 后燃料/电量保持 |

夹具数值：

```text
Before staging: fuel 5200.0 kg, charge 450.0 EC
After staging:  fuel 5200.0 kg, charge 450.0 EC
Warp:           fuel 1500.0 -> 1500.0, charge 450.0 -> 447.6
```

## 3. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261214-215228.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Vessel.ResourceConservation` | 1/1 | `Saved/Logs/Tests-20261214-215243.log` |
| 编辑器全量 `CosmFoundry` | 141/141 | `Saved/Logs/Tests-20261214-215554.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261214-215628.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261214-220132.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261214-220151.log`、`-220211.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261214-220229.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261214-220405.log`、`-220427.log`、`-220446.log` |

## 4. 边界与后续

- `StageFuelKg` 仍是权威存储：分级、分离、读档都走旧字段，容器是只读视图 + 转移数学。
- MONO（RCS 专用推进剂）只注册未消费，RCS 仍烧级燃料（RES-T11）。
- 没有专用资源面板/流率/优先级；HUD 只有一行调试文本。
- 下一步候选：
  1. 用容器数组替换 `StageFuelKg`（含 schema 迁移）——高风险，需与存量基线一起验收；
  2. 或先做 MONO 与 RCS 专用推进剂（改变 RCS 平衡）；
  3. 或转到 S8（尺度/自转/轨道）。