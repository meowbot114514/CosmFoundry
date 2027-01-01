# 01 · Core Framework — 当前进度

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　世界存档 schema 7，兼容读取 1–6。浮动原点、变速与多船状态已有回归记录。 [详细依据](../../SAVE_AND_CRAFT_FORMATS.md)
>
> **下一步**　用旧档跨场景验证船只、站点和运输任务恢复。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

**2026-12-26**　CosmCore 提供无状态分层大气剖面，CosmOrbital 注册天体快照时传入海平面与基准温度。参见 [ADR 0007](../../adr/0007-air-sampling.md)。

> 更新：2026-12-04
> 成熟度：Beta  
> 完成度：70%

## 1. 已完成

- 地表读档在切换世界前解析并验证存档天体。恢复过程使用已经验证的地形定义。

- `UCosmTimeSubsystem`：宇宙时间单源、预设/自由倍率、锁定、倍率上限、`AdvanceAndGetDelta`。
- `UCosmOriginSubsystem`：双精度宇宙米 ↔ UE 厘米、frame drag、50 km rebase、SOI handle 保护。Actor 使用应用完 frame drag 与 rebase 的同帧映射，连续 rebase 按新旧原点的差值更新宇宙原点。
- `UCosmosEventBusSubsystem`：C++ 按频道订阅/退订、Blueprint `OnAnyEvent`。
- `CosmArchTrace` + F10 运行时架构窗口：操作树、调用图、反射结构、dump。
- `UCosmSessionSubsystem`：着陆记录、时间、handoff 飞行状态、燃料/级数、VAB 配置。
- `ACosmFoundryGameMode`：统一创建星系，`-CosmSurface` 仅选择共享世界中的地表出生点。
- **全局存档/读档**：`UCosmSaveGame` + `UCosmSaveSubsystem`，保存时间、全部天体根数、**全部独立飞行器**（位置/速度/级数/燃料/零件表/DecouplerLinks）、VAB、landing/handoff；临时 slot + replace；未知 format/schema 拒绝。
- **存档入口**：`CosmQuickSave` / `CosmQuickLoad` / `CosmSaveSlot` / `CosmLoadSlot` / `CosmSaveList`，启动 `-CosmLoadSlot=`，QA `-CosmSaveAfter=`。
- **玩家菜单**：[开局与续玩](../../PLAY_MENU.md) 通过 `UCosmPlayMenuSubsystem` 使用存档接口，支持开局、手动与自动存档、发射台重试、暂停和游戏设置。新局由 `UCosmSessionSubsystem::ResetForNewGame` 清除上一局跨场景记录。
- **SaveRoundTrip** 自动化测试：写盘、读回、关键字段、多船零件表与 schema 拒绝。
- 系统地图绘制所有 `AVessel`。点击飞船标记可打开 `SWITCH TO VESSEL / SET AS TARGET / CANCEL` 菜单。后台卫星第一击选中，第二击提升并打开同一菜单。设为目标后显示红色目标框，可用于 SAS Target。切换控制后退出地图。控制台 QA 可使用 `CosmNextVessel`。
- **按星球 warp 区间**：`UPlanetDefinition` / `FCosmBodyInfo` 增加 `MaxSettledGroundWarpRate`、`MaxAtmosphereWarpRate`、`MaxSpaceWarpRate`、`SafeWarpAltitudeM`；`CosmWarpPolicy` 纯函数决定地面/大气/太空 cap。地面停稳可到 1000x，脱离大气层后安全高度以上可到 1000x，SOI 为恒星时仍可 100,000x。
- **高 warp 自动 rails**：受控 manual 船在安全高度以上请求 >4x 时自动转 rails，warp 回 ≤4x 自动恢复 manual；轨道近地点低于安全高度时限制 4x，避免一帧跳过再入。
- **4 项 warp 自动化测试**：`Warp.GroundSettled`、`Warp.AtmosphereBand`、`Warp.SpaceBandPerBody`、`Warp.ReentryGuard`。
- `CosmWarpInfo` 控制台命令：打印 SOI、高度、sleep/rest、rails/manual、cap/requested/effective。
- **系统地图深度遮挡**：3D 轨道线在 `DrawMapLine` 内先做 body-sphere 线段裁剪；2D HUD fallback 轨道线用同一个 `CosmMapOcclusion` 做端点/中点深度测试。行星背后的轨道段不再画到星球圆面上；穿行于行星前方的轨道仍可见。
- **4 项地图遮挡自动化测试**：Behind / Front / Miss / SegmentMidpoint。
- **系统地图轨道/焦点/操作升级（2026-12-26）**：实际轨道与机动节点预测轨道统一经 `DrawOrbitDetails` 绘制近/远点、逃逸后父天体参考系具体轨道、下级天体 SOI 飞掠/捕获/撞击及目标 `CA`/`TCA`；`CosmMapOrbitMath` 统一自适应段数、双曲逃逸与遭遇计算。机动六向手柄改为屏幕固定 56 px、世界代理受相机距离 22% 上限约束并由 HUD 绘制；可视化窗口共享 `SCosmVisualizationHost` 稳定槽位 ZOrder，修复点击置顶/拖拽跳动，转移规划器标题栏可拖动。`B` 机库 / `Q` 殖民地 / `M` 地图建立互斥优先级；地图焦点扩展为 Body/Vessel/SwarmRecord（`TAB` 循环 + `FOCUS VESSEL` 菜单），地图行星以真实 `ACosmPlanetActor::FarShell` 地图比例预览显示并关闭恢复。见 [设计](../../Design/MAP_ORBIT_AND_PLANET_PRESENTATION.md)、[验证](../../Verification/MAP_ORBIT_UI_2026-12-26.md)。
- **新增自动化**：`CosmFoundry.Map.OrbitMath`、`CosmFoundry.Flight.MapFocusAndPresentation`、`CosmFoundry.Flight.ScreenPriority`、`CosmFoundry.Flight.VisualizationWindowDrag`、`CosmFoundry.Flight.TransferPlannerDrag`、`CosmFoundry.Rendered.MapOrbitControls`。

## 2. 进行中

- 版本迁移链（CORE-T09）：schema 2 已可用（多船 `vessels[]`）；`MigrateV1ToV2` 留给旧 save 的显式迁移。
- 场景状态机（CORE-T10）：save 已包含 session，但 VAB/地图模式运行中切换仍未统一。
- 时间/原点自动化回归（CORE-T12）：新增 `PlanetFrameAlignment`，覆盖移动锚点、SOI 交班与重复重定位。时间锁定仍待专测。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | `CosmFoundryEditor Win64 Development` 通过 |
| 自动化测试 | 28/28 通过（本模块 2 项 + 4 项 warp policy + 4 项地图遮挡） |
| 手工 | 存档写入/启动读档已实测：120 km 飞船位置/速度/轨道恢复；多船分离后存档→重启读档恢复两艘船与地图标记 |

## 3.1 性能回归（2026-12-09）

- 时间/原点/轨道已接入 `CosmPerf` Counters/Trace 埋点；报告与存档 schema 独立。
- `CosmFoundry.Performance.ApiLifecycle` / `ThreadSafety` / `BufferOverflow` / `ExportReports` 4/4 通过。
- `WorldSmoke`、`TimeWarpSweep`（含 100000× cap）、`OriginRebase`（10/50/200）通过。
- 全量编辑器 62/62；玩法基线 17/17；详细场景与阈值见 [性能测试计划](../../../Tests/PerformancePlan.md)。
- GitHub Actions `Performance Smoke` run `48301322485` PASS（build + API + PERF-003 + artifact）。

## 4. 已知风险

1. **殖民地/任务未入档**：schema 2 保存飞船/天体/session，殖民地与任务状态仍为空。
2. **兼容性**：旧地表存档需要将原切平面位姿转换到行星参考系。
3. **时间跳变遗留**：旧调试命令仍可写 `SetUniverseTime`；自动转移主路径已清理。
4. **事件频道无 schema**：拼写错误只能靠运行时发现。
5. **Origin 飞行验收**：自动化覆盖同帧映射、SOI 锚点变化和重复重定位。真实飞行跨 SOI 仍需端到端检查。

## 5. 下一里程碑

**M1：可保存的单次运行状态（主体完成）**

- [x] `FCosmSaveGame` header/body + schema 2（多船）。
- [x] 保存/恢复宇宙时间、天体轨道根数、全部船状态/零件表、VAB、landing/handoff。
- [x] `CosmFoundry.Core.SaveRoundTrip` 自动化测试。
- [x] 启动 `-CosmLoadSlot=` 实测恢复 120 km 飞船状态。
- [ ] 殖民地/任务分片。
- [ ] schema 迁移链 CORE-T09。

验收：

```text
保存 -> 退出 -> 读档 -> 时间/焦点/飞船轨道/VAB 与保存前一致（容差内）
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
