# 积压清理：存量件调参、整流罩释放、rails 分级 · 2026-12-15

本文件记录对积压项的清理：ROSTER §4.3 的存量件重新标定、整流罩独立释放事件、以及 rails 状态下的分级回归。S8c 记录见 [连续性与尺度档案](S8C_CONTINUITY_SCALE_2026-12-15.md)。

## 1. ROSTER §4.3 存量件调参

| 零件 | 改动 | 原因 |
|---|---|---|
| `nose_cone` | 直径 1.5 → 1.25 m，干重 120 → 100 kg | 原来比它要盖的 1.25 m 油箱还粗 |
| `fin_basic` / `fin_avionics` / `winglet` | 类别 `Structure` → `Wing` | VAB 需要“气动”分类；存档按 `part_id` 解析，不受影响 |
| `tank_mono` | 显示名 “Mono Tank” → “Service Tank” | 单组元推进剂不存在，它实际是 RCS 服务箱 |
| `parachute_drogue` / `parachute` / `parachute_mk25` | 阻力面积 50 → 120 / 1 200 / 1 800 m² | 50 m² 会让 3.5 t 舱以 ~25 m/s 砸地 |
| `lander_can` | 抗撞 8 → 12 m/s | 与 `pod_mk2` 区分定位 |
| 六款油箱 | 补 `Cost`：300 / 500 / 1 400 / 3 600 / 6 000 / 150 | 经济系统接入前的字段准备 |

终速核算（海平面、Cd 1.2）：3.5 t 舱在 Mk16（1 200 m²）上约 **7.6 m/s**，落在“软着陆”区间；`Part.StockRetune` 把这条算式也写进了断言。

**连带影响**：鼻锥改动使参考箭湿质心从 10.495849 → 10.490220、分级后从 18.213983 → 18.204303。`CosmFoundry.Baseline.AssemblyLaunch` 的两处硬编码期望已按新值重录，并在注释里标明原因与日期。

## 2. 整流罩独立释放（`JettisonFairings`）

以前整流罩只能跟着分级一起掉，载荷无法在不丢级的情况下露出。新增：

- `AVessel::HasFairing()` / `JettisonFairings()`：找出当前级所有 `bFairing` 零件，先生成碎片（成功后）再从定义里移除并重建装配；
- 碎片速度 = 母船速度 + 侧向 4 m/s + `ω × r`，整流罩不会沿轴向撞上载荷；
- 失败回滚：任何一个碎片生成失败都会销毁已生成的碎片并保留原船；
- 输入：`JettisonFairing` 绑定 **F9**（F7 已被 `DebugShowcase` 占用），控制器转发到受控/地图船；HUD 提示追加 `[F9] fairing`。

## 3. rails 分级回归

`CosmFoundry.Part.RailsStaging`（游戏上下文）把飞船放进解析轨道（`ForceRailsState`，300 km 圆轨），再执行分级：

- 父船仍在 rails、速度有限；
- 子船携带被释放的一级（2 件）、速度不含 NaN；
- `parent + child` 湿质量守恒。

> 测试自身踩坑：最初用“第一个非父船 AVessel”找子船，结果在演示世界拿到的是关卡自带飞船（18 290 kg / 12 件）。改为“分级前记录集合、分级后取新增者”才正确。

## 4. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261215-024032.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Part.StockRetune` + `Part.FairingJettison` | 2/2 | `Saved/Logs/Tests-20261215-023108.log` |
| `Part.RailsStaging` | 1/1 | `Saved/Logs/GameplayTests-20261215-023046.log` |
| 编辑器全量 `CosmFoundry` | 148/148 | `Saved/Logs/Tests-20261215-024658.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261215-024208.log` |
| 星历/太阳 + rails 分级 | 5/5 | `Saved/Logs/GameplayTests-20261215-024734.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261215-024752.log`、`-024811.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261215-024828.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261215-024912.log`、`-024932.log`、`-024951.log` |

## 5. 行为影响

- 伞面积从 50 m² 提到 120–1 800 m²，**再入与着陆手感变化明显**：落点更软、下降更慢。这是 ROSTER 明确要求的效果，但所有依赖旧伞的旧录像与旧手感描述作废。
- 参考箭质心位移约 5 mm，飞行基线在 1e-5 容差下需要重录（已重录两处）。
- 整流罩释放是新增事件，不改变分级语义；旧配方里的整流罩仍然可以靠分级脱落。
- rails 分级此前没有夹具，现在补上；未发现轨道状态破坏。

## 6. 仍未清掉的积压

| 项 | 状态 | 说明 |
|---|---|---|
| S3b 严格执行机构默认化 | 未做 | 需要飞行基线整套重录（SIM-T22） |
| S7c 容器数组替换 `StageFuelKg` | 未做 | 141 处引用 + 存档 schema 迁移 |
| PART-T18 DataAsset / schema v2 | 未做 | 目录仍是 C++ seed |
| 断裂子树与逐关节拓扑 | 未做 | ASM-T10/T11 |
| W1 四台参考箭 VAB 实飞 | 未做 | 需要人工/脚本飞行验收 |
| Win64 成品包与全新安装验收 | 未做 | 发布前必做 |