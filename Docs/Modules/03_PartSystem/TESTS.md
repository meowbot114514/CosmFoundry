# 03 · Part System — 测试用例

PART-RCS-ROT · `CosmFoundry.Vessel.CF25RQuadRcs` 核对喷口布局和六向权限。 [RCS 验证](../../Verification/RCS_ATTITUDE_2027-01-02.md)

> 编辑器用例覆盖目录、部件状态与分块物理。发射和耗油在游戏世界内验收。

## 1. 自动化

运行 `CosmFoundry.Vessel.CoreHeatState` 与 `CosmFoundry.Vessel.CoreHeatInput`，验证部件默认参数、旧存档回退、实例重排、分级推力废热和各贮箱的燃料热容。

| ID | 测试 | 覆盖 | 状态 |
|---|---|---|---|
| PART-A01 | `CosmFoundry.Part.Catalog` | 目录非空、已知油箱/引擎、类别/参数 | PASS |
| PART-A02 | `CosmFoundry.Part.ModuleStats` | PartModule 聚合 vs `ComputeStats`：质量/燃料/最大级推力 | PASS |
| PART-A03 | `CosmFoundry.Part.UnknownId` | 未知 PartId 返回 null | PASS |
| PART-A04 | `CosmFoundry.Core.SaveRoundTrip` | `FCosmPartState` 入档/读回 | PASS |
| PART-A05 | `CosmFoundry.Part.ModuleLifecycle` | OnStart/OnTick/stage | DOING（接口骨架已存在） |
| PART-A06 | `CosmFoundry.Baseline.PartMassAndThrust` | VAB 发射三部件样船，校验满油、半油及空箱质心、剩余燃料质量和偏置推力力矩 | PASS（2026-12-05，游戏无渲染） |
| PART-A07 | `CosmFoundry.Part.DragCubeOcclusion` | 256 件混合尺寸部件，逐件用两两比较核对上下面遮挡，用三个来流方向核对阻力、压心与最弱连接强度 | PASS（2026-12-10，Win64 Editor） |
| PART-A08 | `CosmFoundry.Part.TenThousandPartPhysics` | 100 列各 100 件，上下端各暴露 100 面。半数部件带箱，四分之一填充时核对 25,000 kg 湿质量，并与逐件参考值比较质心和惯量 | PASS（2026-12-10，Win64 Editor） |
| PART-A09 | `CosmFoundry.Part.LargeVesselRelease` | 四级各 2,500 件，连续分离三次，核对母船保留模块、子船级号及剩油、分离速度，以及碎片批次中的位置、朝向、缩放和数量 | PASS（2026-12-10，Win64 Editor） |
| PART-A10 | `CosmFoundry.Part.SurfaceRocketBatchStage` | 300 件地表火箭经 `StageRocket` 分级后，检查剩余 150 件的位置、上面级保留的 321 kg 推进剂、批次注册状态及可视部件的碰撞设置 | PASS（2026-12-10，Win64 Editor） |
| PART-A11 | `CosmFoundry.Part.CF25` | CF25 四件（pod_mk2/decoupler_m/tank_m/engine_forge）网格绑定、物理不变、PBR 槽、VAB 拾取与 0.45 m 分离器装配高度 12.25 m | PASS（2026-12-25，Editor） |
| PART-A12 | `CosmFoundry.Part.CF25R` | 遍历全部 95 个目录 ID：86 件绑定 `/Game/CF25/SM_<id>` 且槽 0 材质一致，9 件整流罩保持程序化；关闭 `cosm.Parts.CF25` 时全部回退；ATL-1 腿（撞限 22 m/s、枢轴 −0.6 m）与四向 RCS 块（模型铭牌 4×220 N，游戏目录 3000 N/喷口） | PASS（2026-12-28，Editor；2026-12-29 目录追加 f35a 后更新为 95/86，复跑见 F-35A 文档） |
| PART-A13 | `CosmFoundry.Vessel.CF25RQuadRcs` | 单块四向 35° 外倾喷口方向；四块 16 喷口 ±X/±Y/±Z 平衡平移与三轴力矩矩阵满秩（游戏目录 3000 N/喷口） | PASS（2026-12-25，Editor；数值 2026-12-26 更新） |
| PART-A14 | `CosmFoundry.Flight.CF25RPathfinder` | VAB 载入 24 件整机、发射台静止、4 腿/16 喷口、分离后 13 件着陆级、六向 RCS 权限与 +Z 脉冲 | PASS（2026-12-25，Game） |
| PART-A15 | `CosmFoundry.Flight.CF25RAscentToOrbit` | 整机自动上升入轨：Pe 145.1 km、e 0.0115、Stage 1 剩油 5,085 kg、maxQ 18.9 kPa | PASS（2026-12-25，Game） |
| PART-A16 | `CosmFoundry.Part.FairingJettison` | 2.5 m 接口环 + 筒段 + 头锥、3 瓣抛罩：6 片碎片、210 kg 段质量守恒、接口环保留、二次调用 no-op | PASS（2026-12-25，Win64 Editor） |
| PART-A17 | `CosmFoundry.Part.FairingPetalCounts` | 2/3/4/6 瓣时每段 N 片碎片、环保留、质量守恒 | PASS（2026-12-25，Win64 Editor） |
| PART-A18 | `CosmFoundry.Part.LegacyFairingDefault` | 无配置旧环隐式 2 瓣整罩（4 片，210 kg = 旧 320 − 环 110）、环保留；旧全高变换迁移底面不变 | PASS（2026-12-25，Win64 Editor） |
| PART-A19 | `CosmFoundry.Part.FairingMeshGeneration` | 运行时环/筒段/头锥/单瓣网格生成、1 m 包络、瓣数缓存键 | PASS（2026-12-25，Win64 Editor） |
| PART-A20 | `CosmFoundry.Vab.FairingDesigner` | 瓣数归一化；沿 +Z 堆叠；点击部件打开弹窗；瓣数同步整条堆叠；Vessel 定义与 craft JSON 往返；旧 craft 迁移、隐式罩替换 | PASS（2026-12-25，Win64 Editor） |

| PART-A21 | `CosmFoundry.Part.F35A` / `.Aero` / `.Performance` | 单件 F-35A：目录参数（9,980 kg 空重、8,390 kg 油、191.3 kN、Isp 1,200 s）、前三点轮式起落架与 2.56° 停机仰角、Cd0 与跨声速峰、失速/失速后、超声速升力衰减、俯仰/偏航静稳定、阻尼、12 g 限幅、11 km 配平、空气涡轮推力衰减与升限包络 | 见 [F-35A 文档](../../../Verification/F35A_AIRCRAFT_2026-12-29.md) 执行记录 |
| PART-A22 | `CosmFoundry.AeroLab.F35A` / `CosmFoundry.Flight.F35ALaunch` | 风洞参考量 42.7 m²/MAC 4.17、静态系数与扫描、120/240 Hz 释放；VAB 单件 `f35a` 滚出 900 m 跑道（解析道面、3 轮点、无垂直夹持）、满油门滑跑、68 m/s 抬前轮、12° SAS 保持、约 83 m/s 离地并在 512 m 处爬升 5 m（耗油、无损伤） | 见 [F-35A 文档](../../../Verification/F35A_AIRCRAFT_2026-12-29.md) 与 [跑道与横向起飞](../../../Verification/RUNWAY_TAKEOFF_2026-12-29.md) 执行记录 |

运行部件回归和实际耗油场景。万件用例另记录一次阻力几何构建耗时，单位为毫秒。

- `CosmFoundry.Part.Aero.Loads` 检查无翼攻角、正反向阻力、横流、跨音速、失速、移翼、安装旋转、角阻尼和真空。
- `CosmFoundry.Part.Aero.Geometry` 检查局部遮挡、方向、分级、伞阻、质量、载荷缩放与静稳定裕度。
- `CosmFoundry.Part.AeroThermalScale` 联合检查气动和热算的容量、物理结果与 P99 耗时。

```powershell
.\Scripts\Test\RunTests.cmd -TestFilter CosmFoundry.Part
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline.PartMassAndThrust
```

### PART-A02 期望

对固定 `FCosmVabConfig`：

- 总干质量 = 所有零件 `DryMassKg` 之和。
- 总燃料容量 = 所有油箱 `CapacityKg` 之和。
- 每级推力 = 该级引擎 `MaxThrustN` 之和。
- 每级 Isp = 推力加权平均。
- Δv 使用齐奥尔科夫斯基公式；容差 1%。

## 2. 手工验收

| ID | 场景 | 步骤 | 期望 |
|---|---|---|---|
| PART-M01 | 目录完整 | VAB 浏览全部类别 | 每个类别至少一个可用零件 |
| PART-M02 | 参数一致 | 同一零件在目录/统计/飞行 HUD 的质量/推力 | 数值一致 |
| PART-M03 | 挂点 | 顶/底/径向连接 | 连接稳定；不允许占用节点重复连接 |
| PART-M04 | 分离器 | 放置分离器并分级 | 正确分离/产生 debris |
| PART-M05 | 机翼 | 放置机翼并进入大气 | 有升力；攻角变化合理 |
| PART-M06 | 电池/太阳能 | 放置电池/太阳能板 | 当前不消耗 EC；记录为缺口 |

## 3. 缺口

1. 目录是代码 seed，测试需要构造 `UPartDefinition`，没有资产驱动测试。
2. PartModule 已挂载/OnStage，但 OnStart/OnTick 尚未接入 AVessel tick。
3. 电池与太阳能待增加行为断言。RCS 的安装和力矩使用 `CosmFoundry.Vessel.RcsBalance` 验证，侧装对接口及自定义喷口使用 `CosmFoundry.Mods.FlightHardware` 验证。
4. 统计测试应覆盖多级/助推器/捆绑，不只单级。
