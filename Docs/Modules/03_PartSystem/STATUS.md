# 03 · Part System — 当前进度

四喷口块按模型排气方向取反作用力。蓝白双层喷流按实际开度显示。 [RCS 验证](../../Verification/RCS_ATTITUDE_2027-01-02.md)

> [阶段核对 · 2027-01-01](../../PROGRESS.md)　F-35A 与 F/A-18D 已有目录、气动和部件测试。模型检查覆盖 85 个 GLB 部件。 [详细依据](../../Verification/FA18D_AIRCRAFT_2026-12-31.md)
>
> **下一步**　逐项核对新资产依赖、凸包轮廓、活动面和打包加载。

下方保留各轮开发记录，日期和估算仅适用于对应阶段。

> 更新于 2026-12-28
> 成熟度：Alpha  
> 完成度：80%

## 1. 已完成

- 目录与演示飞船的指令舱、发动机和贮箱共用[可选内部热节点](../../Design/VESSEL_HEAT.md)，按实例保存内部温度。

- 气动按实际装配旋转、形状、六向遮挡与质心附近角速度计算。开伞载荷作用于伞包安装点。手动飞行与近地刚体共用逐件受力，参见[气动设计](../../Design/VESSEL_AERO.md)。
- `UPartDefinition` 覆盖身份、质量、视觉、挂点、引擎、油箱、气动、实用、电源、科学、成本。
- 执行机构数据：发动机 `GimbalRangeDeg`/`GimbalRateDegPerSec`，指令舱 `ReactionWheelTorqueNm`/`ReactionWheelMomentumNms`/`ReactionWheelECPerSec`；目录已给出大气 5°、真空 3° 摆角与按干质量缩放的三角反作用轮。权限计算与门槛见 [S3 验证记录](../Verification/S3_ACTUATORS_2026-12-13.md)。
- 外观与物理已拆分为 `FCosmPartVisualSpec Visual` 与 `FCosmPartPhysicsSpec Physics`：网格、材质、枢轴修正、渲染尺寸只影响画面；质量、尺寸、局部质心、对角惯量、碰撞代理与气动形状决定飞行和接地。换外观后质量、惯量、挂点与离地间隙保持不变。
- 旧档兼容：schema ≤ 6 的零件快照仍以 flat 字段（`dryMassKg`/`meshScaleM`/`shape`/`tint`/`wingAreaM2`/`liftCoefficient`）保存，读档按 transient 字段导入后由 `MigrateLegacyConfig()` 迁移到新配置；新快照写 `Visual`/`Physics` 与 `bConfigMigrated`，不会再次迁移。
- 接地间隙改由物理碰撞代理计算（`CosmVesselAssembler::ComputeGroundContactClearanceM`），不再取决于渲染网格。
- `FCosmAttachNode` 顶/底/径向挂点数据。
- **全目录造型补齐（2026-12-28）**：除既有 18 个 CF25R 网格与 9 个程序化整流罩外，其余 67 个现役件全部具备独立造型并接入 `/Game/CF25`；37 个预留件也补齐源模型，但保持 `reserved`、不导入包。机库总覆盖 86 个独立网格 + 9 个程序化罩件，共 105 个新模型、1,710,700 三角面（2026-12-29 追加单件飞行器 `f35a`）。明细与验收见 [库存部件建模](../../Design/FLEET_MODELS.md) 与 [F-35A 接入与标定](../../Verification/F35A_AIRCRAFT_2026-12-29.md)。
- `CosmVesselPartCatalog` 代码目录（2026-12-29）：**95 个零件 ID** = 原 94 件（82 个历史库存件 + 6 个已激活 opaque `cfp-*` CF25R 件（`cfp-000002/000004/000005/000006/000048/000049`）+ 6 个 2026-12-25 整流罩套件新增的筒段/头锥（`cfp-000042…000047`，3 个尺寸 × Barrel/Nose），实战/伙伴：见下）+ **1 个单件整体机 `f35a`**（`EPartCategory::Command`、`ECosmPartShape::Aircraft`，`FCosmPartAircraftSpec` 与 `Engine.bAirBreathing`）；旧 `fairing_s/m/xl` 改为接口环。整流罩改为「接口环 + 沿 +Z 堆叠 Barrel/Nose 段」的游戏内搭建，点击任意段弹出 FAIRING DESIGNER 设置 2/3/4/6 瓣并同步整条堆叠；抛罩时筒段/头锥按瓣数分解为碎片，接口环保留。旧 craft/存档自动补 2 瓣隐式默认罩。W1 清单见 [ROSTER 4.2](ROSTER.md)，验收见 `CosmFoundry.Part.W1Catalog`。设计见 [FAIRING_KIT](../../Design/FAIRING_KIT.md)。
- 整流罩兼容：旧 `fairing_*` ID 永久保留为接口环；新增不透明 ID `cfp-000042…000047` 已在 `part_identity_registry.json` 登记为 active（当前 132 identities = 83 active legacy + 12 active opaque catalog parts + 37 reserved opaque parts；2026-12-29 加入 `f35a`）。`FCosmFairingConfig` 随 VAB 实例、`BuildDefinition` 快照、craft JSON 和世界存档（schema 6 可选字段）传递。
- `FCosmAntennaSpec` 天线频段/功率/增益/带宽/中继/距离；4 种信号部件。
- `bFairing` 独立标记；整流罩与降落伞作为释放事件进入 VAB 释放序列。
- `FCosmVesselPartInstance` 零件实例（定义 + 变换 + stage）。
- `ComputeStats` 聚合干质量、燃料、推力、Isp、TWR、Δv、机翼。
- VAB craft JSON 保存/加载，含 `format`/`schema` 校验。
- `UCosmPartModule` / `FCosmPartState` / `UCosmEngineModule` / `UCosmTankModule`。
- 飞行中分级触发 `OnStage`，留下的部件继续使用原有 `PartModules` 实例与视觉组件。达到 256 件的设计按级、网格和颜色分批，每个实例化网格组件最多容纳 128 件。带分离器的级生成一艘子船，未安装分离器的级按视觉批次生成碎片。
- 零件状态已进入 schema 1 存档（`Player.PartStates`）。
- `AVessel` 在组装和分级时汇总在船部件的干质量分布，以及各级油箱满载时的燃料分布。耗油后按各级填充比例合并，更新船体坐标系下的湿质心（m）与完整 3×3 惯量张量（`FCosmInertiaTensor`，含安装旋转与平行轴项）；对角 `InertiaDiagonalLocalKgM2` 保留为控制器/HUD 视图，飞行积分使用滤波后的逆张量。查询 `GetPartMassStates` 时生成当前逐件质量明细，继续使用存档里的各级剩余燃料。
- 每次装配或分级按部件横截面划分空间区域，查询上、下方遮挡，再汇总各迎风面的面积系数及位置矩。飞行中由来流方向求合力和压心。万件夹具、逐件对照和实飞用例见[部件测试](TESTS.md)。

- RCS 按喷口推力、安装朝向和湿质心驱动实际平移。小型和中型对接口按规格、端口位置及法线进行物理捕获，内容包可自定义这些部件属性。
- **CF25R 模型资产接入（2026-12-25）**：合并 `art/cf25-real-1224` 的 `Art/CF25R` 源模型与 `design/part-identity-1224` 注册表，并接入 `/Game/CF25` 11 个 `SM_*` + 20 个 `M_MB_*` 材质（`cosm.Parts.CF25` 默认 1，`/Game/CF25` 纳入 Cook）。新增 PAF、级间适配器、尾段罩、栅格舵、ATL-1 着陆腿（`bLandingLeg`、22 m/s、碰撞脚随 0.6 m 行程对齐）与四喷口 RCS 块（模型铭牌 4×220 N；游戏目录 2026-12-26 起调为 3000 N/喷口以让 38 t 着陆级 RCS 平移可用，+Z/-Z/+Y/-Y 外倾 35°）；`decoupler_m` 物理高度收矮为 0.45 m 对齐模型。VAB 预览保留 CF25R 多材质网格槽 0 导入材质。注册 `cosmfoundry.base:cf25_pathfinder`（24 件、4 腿 + 16 喷口、湿 134,292 kg、TWR 1.82、Δv 6,993 m/s）并增加 VAB `CF25R` 按钮与 `-CosmStockCraft=` 启动入口；详见 [CF25R Pathfinder 验证](../../Verification/CF25R_PATHFINDER_2026-12-25.md)。

## 2. 进行中

- `OnStart/OnTick` 尚未接入 AVessel tick；模块目前主要是状态/聚合。
- 电池和太阳能仍待接入飞船资源系统。
- 目录仍是代码 seed，不是 DataAsset 集合。
- 完整清单设计（79 件：48 现有 + 31 新增，分 W1/W2/W3 三波）见 [ROSTER.md](ROSTER.md)，尚未实现。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | `CosmFoundry.Part.CF25R`（逐一遍历 95 个目录 ID：86 件独立网格＋9 件程序化罩件）、`PartLegacyMigration`、`PartSnapshotMigration`；`CosmFoundry.Part` 30/30、`Vab+Assembly+AeroLab+Vessel` 58/58（2026-12-28）；2026-12-29 追加 `f35a` 后复跑见 [F-35A 文档](../../Verification/F35A_AIRCRAFT_2026-12-29.md) |
| 手工 | VAB 放置/发射/分级可用；气动/机翼可用 |

## 4. 已知风险

1. **字段“存在但未生效”**：`BatteryEC`、`SolarECPerSec` 只在目录里赋值，没有运行逻辑；容易被误认为已完成。RCS 已由 `CosmRcs` 接入（推力/朝向/级燃料），不在这一列。
2. **PartId 稳定性**：重命名没有迁移表，旧 craft 会丢零件。
3. **目录不可扩展**：新增零件必须改 C++ seed。
4. **无零件状态**：损伤、资源、开关等 per-part 状态没有容器。
5. **统计/飞行重复风险**：新增逻辑若绕过 `FCosmVesselStats`，会造成 VAB 与飞行数值分叉。

## 5. 下一里程碑

**M3：PartModule 最小闭环**

1. [x] `UCosmPartModule` 接口 + `FCosmPartState`。
2. [x] 基础引擎/油箱模块类；AVessel 聚合 `PartModules`。
3. [ ] `OnStart/OnTick` 接入资源系统（与 06 模块联动）。
4. [x] 4 项测试覆盖（目录/统计/未知 ID/存档往返）。

验收：

```text
- 新增一种零件不需要改 AVessel
- VAB 统计与飞行 HUD 数值一致
- craft 保存/加载后 stage/transform/PartId 不变
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [完整零件清单（提案）](ROSTER.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
