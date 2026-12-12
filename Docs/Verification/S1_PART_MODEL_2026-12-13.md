# S1 部件模型与物理解耦 · 2026-12-13

本文件记录交接文档 S1 的落地内容：外观配置与物理配置分离、旧档快照迁移、验证证据与剩余问题。S0 记录见 [S0 正确性](S0_CORRECTNESS_2026-12-13.md)。

## 1. 改动摘要

`UPartDefinition` 的零件数值拆成两组，飞行与接触只读 `Physics`，渲染只读 `Visual`：

| 配置 | 字段 | 作用 |
|---|---|---|
| `FCosmPartVisualSpec Visual` | `Mesh`、`Material`、`Shape`、`MeshScaleM`、`PivotOffsetM`、`Tint` | 网格、材质覆盖、占位形状、渲染尺寸与枢轴修正；`MeshScaleM` 为零时回退到物理尺寸 |
| `FCosmPartPhysicsSpec Physics` | `DryMassKg`、`SizeM`、`CenterOfMassM`、`InertiaDiagKgM2`、`CollisionProxy`、`CollisionProxyExtentM`、`AeroShape`、`DragCoefficient`、`WingAreaM2`、`LiftCoefficient` | 质量、尺寸、局部质心、对角惯量、碰撞代理与气动 |

配套改动：

- `Physics.GetProxyExtentM()`：碰撞代理半尺寸，零值时取 `SizeM * 0.5`。
- `Physics.GetInertiaDiagKgM2()`：未显式设置时按实心长方体从质量与尺寸推导，对称装配保持原惯量数值。
- `AVessel::BuildMassDistributions`：质心加入部件局部质心（按安装旋转变换），惯量使用部件的对角惯量并按安装朝向映射；推力作用点改用安装位置而不是质心。
- `AVessel` 的质量分布与 `CosmVesselAssembler::ComputeStats` 都改读 `Physics`，VAB 布局、挂点与接地间隙同样只依赖 `Physics`。
- 接地间隙抽成 `CosmVesselAssembler::ComputeGroundContactClearanceM`，按碰撞代理计算，渲染网格不再影响接触面。
- `BuildPartVisuals` 应用 `Visual.Material` 覆盖与 `Visual.PivotOffsetM` 枢轴修正；批量实例路径同样保留材质。
- 目录（`CosmVesselPartCatalog`）与演示装配器（`CosmVesselAssembler::AddPart`）同时写两组配置并标记 `bConfigMigrated`。

## 2. 旧档与旧配方兼容

- **世界存档**：`Vessels[].Parts[].StockGeneratedDefinition` 是程序生成零件的 JSON 快照。schema ≤ 6 只有 flat 字段（`dryMassKg`、`meshScaleM`、`shape`、`tint`、`wingAreaM2`、`liftCoefficient`）。这些字段保留为 `UPROPERTY(Transient)` 兼容镜像；`RestoreParts` 导入时不再跳过 transient，随后调用 `MigrateLegacyConfig()` 写入 `Visual`/`Physics`。新快照带 `bConfigMigrated = true`，不会二次迁移。
- **VAB craft JSON**：格式未变，仍只存 `part_id`、`loc_m`/`rot_deg`/`scale_m` 与分级；零件数值由目录解析。
- **Mod**：仍通过 `base_part` 复用基础零件并覆盖 `dry_mass_kg`（写入 `Physics`）；外观继承基础零件。
- **旧档实测**：本轮之前保存的 `PQSQA_5de43d…`（schema 6、flat 快照）可直接读档并继续飞行。

## 3. 验证证据

构建：`CosmFoundryEditor Win64 Development` 成功（`Saved/Logs/Build-CosmFoundryEditor-Development-20261213-050534.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Vessel.PartModelDecoupling` + `PartLegacyMigration` + `PartSnapshotMigration` | 3/3 | `Saved/Logs/Tests-20261213-050548.log` |
| 编辑器全量 `CosmFoundry` | 129/129 | `Saved/Logs/Tests-20261213-050618.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261213-050649.log` |
| 旧档读档（S1 之前的存档） | 1/1 | `Saved/Logs/GameplayTests-20261213-051144.log` |
| 新档保存 / 恢复 | 1/1、1/1 | `Saved/Logs/GameplayTests-20261213-051201.log`、`-051220.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261213-051313.log`、`-051336.log`、`-051356.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261213-051420.log` |

解耦测试数据（同一次运行）：

```text
Compact visual:   dry 1550.0 kg, wet 5550.0 kg, dV 3752.6 m/s
Oversized visual: dry 1550.0 kg, wet 5550.0 kg, dV 3752.6 m/s
Ground clearance: compact 1.50 m, oversized 1.50 m
```

两套外观的渲染尺寸分别为 2×2×6 m 与 9×9×21 m，质量、湿质量、Δv、吸点、惯量与离地间隙完全一致；若接地间隙仍按渲染尺寸计算，超高外观会得到 9 m 而不是 1.5 m。

## 4. 行为影响

- 目录零件与演示装配器的 `Physics.SizeM` 等于原先的 `MeshScaleM`，因此对称装配的质量、惯量与接地间隙与改动前一致（Baseline/Flight 50 项、渲染 4 项均通过）。
- 旧存档里被手动改过 `scale_m` 的实例现在只改变外观，不再改变惯量；这是本轮解耦的目标语义，记录在此避免误判为回归。
- `Stats.WetMassKg`、`LaunchTWR`、`DeltaVMps` 继续由 `ComputeStats` 统一提供，VAB 与飞行未分叉。

## 5. 剩余问题与下一步

- 完整 3×3 惯量与逆惯量、局部轴旋转、平行轴合成与近奇异保护属于 S2（物理 Phase 1B）；本轮只提供数据与对角合成。
- `CollisionProxy`/`CollisionProxyExtentM` 已参与接地间隙；逐点多体接触求解仍待 S4。
- 材质与枢轴目前只有代码目录与 DataAsset 字段，尚无编辑器内容与正式网格资源；换正式模型时用 `Visual` 覆盖即可，无需改物理。
- 零件目录仍是代码 seed，schema v2 与 DataAsset 迁移见 PART-T10/T11/T18。