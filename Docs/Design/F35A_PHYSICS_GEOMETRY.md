# F-35A 刚体物理几何细化方案与原型（2026-12-30）

> 背景：[F-35A SU2 气动验证](../Verification/F35A_SU2_AERO_VALIDATION_2026-12-30.md) 表明 17 个手工气动盒与 `Art/CF25R/f35a/F35A.blend` 实际模型偏离较大（盒心与实际部件质心最大差约 1.9 m），而刚体物理原先对 `f35a` 只用 `FCosmPartPhysicsSpec.SizeM = 3.323 × 10.722 × 15.670 m` 的单盒代理（`ECosmCollisionProxy::Box`）。本文给出从实际模型提取“贴合建模”的刚体物理几何的可行方案，原型数据已生成；**运行时接入已于 2026-12-31 完成**（见 §7）。

## 1. 现状与可用素材

- **物理几何入口**：`FCosmPartPhysicsSpec`（`CosmVesselTypes.h`）每个部件只有一个碰撞代理：`ECosmCollisionProxy { Box, Sphere, Capsule, None, Frustum }` + `CollisionProxyExtentM`。`f35a` 走 `Box`（半尺寸 = `SizeM/2`）。
  - Chaos 复合体：`ACosmChaosVesselBody::BuildCompound`（`CosmChaosVesselBody.cpp`）逐部件建一个 `UBoxComponent`（或 `Frustum` 走 `UProceduralMeshComponent::AddCollisionConvexMesh` 凸包）并 `WeldTo(Core)`，按体积密度分配质量。
  - 解析接触/地形：`AVessel::BuildHullContactCache`（`CosmVesselActor.cpp:144`）把每部件碰撞代理的角点（盒 8 角 / 圆台两圈 64 点）加入 `OutCorners`；`SelectHullSupportPoints` 从中挑最多 8 个最低支撑点参与接触；另有 `LowestZ/BellyClearanceM/EnterChaosSurface`、`CosmVesselAssembler::ComputeLowestPartBottomM`、`CosmVesselSimulationSubsystem` 包围盒等直接用 `GetProxyExtentM()`。
  - 标定不变量：湿重 18,370 kg、CG `(0,0,-0.735)`、惯性对角 `(179300, 95080, 43460)`、三点起落架 `LandingGearPointsM`、跑道起飞标定。`SizeM` 是 3.323×10.722×15.670 m 的包络。
- **实际模型**：`Art/CF25R/f35a/F35A.blend`（827 个命名网格对象、729,298 三角面；集合 `01 Airframe / 02 Cockpit / 03 Chin / 04 Inlet and shoulders / 05 Wing / 06 Empennage / 07 F135 / 07b Airflow / 08 Exterior fittings`），转换到部件系（+X 上、+Y 展向、+Z 机头，包围盒居中）后包络恰为 3.323×10.722×15.670 m。
- 游戏内渲染网格 `Art/CF25R/f35a/f35a_asset.blend` / `SM_f35a`（39,384 三角面）在导入时已带 UE DOP10Z 凸分解简单碰撞（`Tools/PartStudio/import_fleet.py`），但那是 StaticMesh 的资产碰撞，`ACosmChaosVesselBody`/解析接触并不读取它。

## 2. 三条可行路线

| 路线 | 做法 | 形状数/顶点 | 贴合度 | 引擎改动 | 评价 |
|---|---|---|---|---|---|
| A. 每部件 OBB 列表 | 对每个实际部件（按模型集合/对象名分段）拟合有向包围盒 | 15 个 OBB，120 角点 | 中（仍为盒，但尺寸/朝向/位置来自模型） | 最小：现有盒路径循环化即可 | 过渡方案，翼/尾仍无法表达后掠/外倾的真实轮廓 |
| **B. 每部件凸包列表（推荐）** | 按部件分段后对实际顶点求凸包并贪心压缩到 ≤64 点/包 | **15 个凸包，727 顶点** | **高**：模型 98.75% 顶点在凸包内 10 mm 内，最大外露 2.75 cm | 中：沿用 Frustum 的 `AddCollisionConvexMesh` + 顶点云支持函数 | 直接贴合模型外形，Chaos 与解析接触都有现成挂点 |
| C. 凹分解 / 三角网格 | V-HACD/CoACD 每部件多凸包，或 `UProceduralMeshComponent` 复杂碰撞 | 30–60+ 凸包或 4 万三角 | 最高（含进气道/喷口内腔） | 大：Chaos 形状多、解析接触需多凸包 GJK/顶点流 | 当前刚体接触/坠毁不需要内腔细节，可后置升级 |

## 3. 原型结果（路线 B，已生成）

脚本：
- `Tools/PartStudio/export_f35a_mesh.py`（Blender 5.2 headless，导出 `F35A.blend` 的 366,883 顶点 / 729,298 三角面到部件系 npz）。
- `Tools/PartStudio/build_f35a_hulls.py`（按集合/名称分段 → `scipy.spatial.ConvexHull` → 贪心 ε-覆盖压缩：从 26 方向支撑点出发，反复加入最大越界顶点直到所有顶点距凸包 ≤10 mm 或达到 64 顶点；同时给出 PCA OBB 参考）。

产物：
- `Art/CF25R/f35a/f35a_collision_hulls.json`（15 个凸包：部件名、凸包顶点（部件系米）、质心、体积、表面积、OBB 参考、覆盖统计）。
- `Art/CF25R/f35a/verification/f35a_collision_hulls.png`（模型点云 + 15 个凸包三视图）。

| 凸包组 | 保留顶点 | 体积 m³ | 表面积 m² | 质心 (X 上, Y 右, Z 头) | OBB 参考尺寸 m | 相对当前气动盒心偏移 m |
|---|---:|---:|---:|---|---|---|
| FuselageNose | 72 | 2.64 | 11.7 | (−0.78, 0.00, 5.60) | 3.42×1.43×1.24 | (−0.78, 0.00, +0.05) |
| FuselageCockpit | 73 | 11.88 | 30.7 | (−0.48, 0.00, 3.22) | 5.00×2.17×2.86 | (−0.68, 0.00, +0.22) |
| FuselageCenter | 73 | 30.21 | 63.0 | (−0.77, 0.00, −1.55) | 7.38×3.71×2.08 | (−0.77, 0.00, −1.05) |
| FuselageAft | 72 | 25.68 | 58.6 | (−0.81, 0.00, −2.96) | 3.73×7.66×1.94 | (−0.76, 0.00, +1.24) |
| Nozzle | 72 | 0.84 | 5.1 | (−0.83, 0.00, −6.15) | 1.29×1.29×0.80 | (−0.83, 0.00, +0.80) |
| IntakeL / IntakeR（镜像） | 59 | 2.67 | 10.9 | (−0.76, ∓0.94, 2.28) | 2.45×1.84×1.47 | (−0.74, ±0.48, −0.07) |
| WingInnerL / R（镜像） | 49 | 3.30 | 23.3 | (−0.62, ∓2.00, −1.86) | 6.07×2.21×0.68 | (−0.30, ±0.14, −1.91) |
| WingOuterL / R（镜像） | 26 | 0.70 | 11.7 | (−0.55, ∓4.05, −2.58) | 3.48×2.64×0.23 | (−0.19, ±0.15, −1.74) |
| StabilatorL / R（镜像） | 29 | 1.13 | 14.0 | (−0.60, ∓1.67, −6.03) | 4.31×2.96×0.38 | (−0.48, ±0.28, −0.30) |
| VerticalTailL / R（镜像） | 42 | 1.54 | 12.9 | (+0.10, ∓1.62, −5.22) | 4.40×2.31×0.66 | (−0.40, ±0.20, +0.52) |

- 15 个凸包合计体积 **89.9 m³**，是单盒包络 558.3 m³ 的 **16.1%**；总顶点 **772**（26–73 点/包）；模型 366,883 顶点中 **98.52%** 位于凸包并集内（10 mm 容差），最大外露 **2.96 cm**（p99 1.19 cm，来自座舱/喷口曲面）；将顶点沿质心方向外扩 ~3 cm 或 ε 收紧到 5 mm 可做到 100% 覆盖。
- **严格左右对称（2026-12-30 更新）**：`build_f35a_hulls.py` 对 L/R 成对部件（进气道、内/外翼、平尾、垂尾）用“右侧点 ∪ 镜像后的左侧点”求一个规范凸包，R 用本体、L 直接取 `y → −y` 镜像；对 5 个中心线部件（机身 4 段、喷口）用自身镜像点并集求包，并把贪心选点按镜像成对加入。输出 JSON 的 `symmetry_max_error_m = 0.0`（L/R 顶点逐点镜像误差 0），各中心线凸包质心 `y = 0.00`。顶点数由 727 增至 772、体积 90.2 → 89.9 m³；`Tools/PartStudio/build_f35a_hulls.py` 重新生成 `Art/CF25R/f35a/f35a_collision_hulls.json` 与 `verification/f35a_collision_hulls.png`。
- 覆盖按 15 组组织：机翼内/外各 2、平尾 2、垂尾 2、进气道+前肩（合并原 LERX 区）2、机身 4 段 + 喷口。
- **与当前气动盒对比**：现有 17 盒的偏差不是小误差——机翼盒在 Z 向偏了 1.8–1.9 m、机身中段偏 1.1 m、喷口偏 0.8 m，且真实机翼根弦约 6 m（盒为 4.4 m）。这解释了 SU2 验证里盒体几何的失真；细化后的凸包质心/体积/投影面积可直接作为后续气动部件几何的基准。

## 4. 引擎接入设计（路线 B）

1. **数据结构**（`CosmVesselTypes.h`）：
   ```cpp
   USTRUCT(BlueprintType)
   struct FCosmCollisionHull
   {
       GENERATED_BODY()
       UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Part|Physics") TArray<FVector> VerticesM; // 部件系，相对部件原点
       UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Part|Physics") double VolumeM3 = 0.0;
   };
   // FCosmPartPhysicsSpec 追加：
   UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Part|Physics") TArray<FCosmCollisionHull> HullShapes;
   bool HasHullShapes() const { return HullShapes.Num() > 0; }
   double HullSupportM(const FVector& Dir) const;   // max(V·Dir)
   ```
   为空时保持现有 Box/Sphere/Capsule/Frustum 逻辑（所有其它部件和旧存档不变）。`f35a` 的 `SizeM`（包络）、`CenterOfMassM`、`InertiaDiagKgM2`、`LandingGearPointsM` 全部保留；`f35a` 凸包最低点 X≈−1.661 m 与现单盒底面 −1.6615 m 仅差 0.3 mm，因此 `ComputeGroundContactClearanceM`/起落架姿态不变。
2. **Chaos 复合体**（`CosmChaosVesselBody.cpp::BuildCompound`）：对 `HasHullShapes()` 的部件，按 `Frustum` 的现成路径（`UProceduralMeshComponent::AddCollisionConvexMesh(Points*100)`，`bUseComplexAsSimpleCollision=false`）为每个凸包建一个形状并 `WeldTo(Core)`；每形状体积 = `VolumeM3`，密度 = `PartMass × (hull.Volume / ΣVolume) / hull.Volume`，把 `ShapeInfo` 记录为多形状即可；`UpdateMassProperties` 同步更新。
3. **解析接触/支撑**（`CosmVesselActor.cpp`、`CosmVesselAssembler.cpp`、`CosmVesselSimulationSubsystem.cpp`）：
   - `BuildHullContactCache`：`HasHullShapes()` 时把每个凸包的 `VerticesM` 经 `Center + Rotation.RotateVector(V)` 全部加入 `OutCorners`（727 点/架，远小于现有逐帧开销），`SelectHullSupportPoints` 自动挑最低 8 点。
   - `LowestZ/BottomM`（`CosmVesselActor.cpp:839`）、`BellyClearanceM`（`:1535`）、`EnterChaosSurface` 最低形状（`:4748`）、`ComputeLowestPartBottomM`（`CosmVesselAssembler.cpp:660`）：改用 `HullSupportM(Rot.Unrotate(-Up))` 或等价最低点（遍历 727 点取 min）。
   - `BoundsFor`（`CosmVesselSimulationSubsystem.cpp:534`）：取各凸包顶点 AABB 的最大 extent（或缓存 `ExtentM`）。
   - `CosmContact::MakeBoxPlaneManifold` 目前不在 `f35a` 的地形主路径（走 `HullContactPoints`），若仍被其它接触调用再按凸包循环扩展。
4. **气动/显示复用（可选但推荐）**：同一份凸包（或原始分段网格）可写入 `FCosmAirframeComponent` 的新字段 `HullPointsM` 并用模型质心/投影面积替换手工 `CenterM/AreaM2/SideAreaM2`（`AeroMonitor` 画真实轮廓、`parts.csv` 输出真实中心）；气动系数总量保持标定不变，先以新几何跑 `Part.F35A.*` 与 SU2 复算，再决定是否微调系数（避免破坏 11 km 配平 0.416/0.0470/L/D 8.85 与静稳定度测试）。
5. **数据落地（已实现）**：由 `f35a_collision_hulls.json` 生成静态表 `CosmVessel/Private/CosmF35ACollisionHulls.inl`（严格对称版 772 顶点、体积 89.93 m³），`CosmPartCatalog::CreatePart("f35a")` 的 `ConfigureModelGeometry` 填入 `HullShapes`；不在运行时读文件，保证打包与确定性。`CosmFoundry.Part.F35A.Catalog` 已断言：15 包、772 顶点、总体积 89.93 m³、`HullSupportM(+Z)≈7.835`、`HullSupportM(-X)≈1.6612`、`HullSupportM(+Y)≈5.361`、左右镜像闭合。

## 5. 限制与后续

- 凸包会填平凹腔（进气道内腔、喷口内壁、起落架舱），对撞地/坠毁/跑道接触是标准且可接受的保守包络；若需要凹腔级碰撞，路线 C 用 V-HACD 对进气道/喷口单独多凸包。
- 原型分段按集合名 + Z 区间切分（机身 4 段、喷口、进气道+前肩、内/外翼、平尾、垂尾），未沿用 17 盒中 LERX 独立段；正式接入前可按需要把进气道肩部再拆 LERX（或维持 15 包更简洁）。
- 本体数据 15 包 772 点对 Chaos（15 个凸碰撞形状）与解析支撑点（772 次点积）都很轻；同屏大量 F-35A 时仍可只在需要接触的 LOD/阶段构建 Chaos 形状。
- 2026-12-30 原型轮只生成了数据与脚本；2026-12-31 已按下节完成运行时接入。

## 6. 相关文件

- `Tools/PartStudio/export_f35a_mesh.py`、`Tools/PartStudio/build_f35a_hulls.py`
- `Art/CF25R/f35a/f35a_collision_hulls.json`
- `Art/CF25R/f35a/verification/f35a_collision_hulls.png`
- 现有物理入口：`Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h`（`FCosmPartPhysicsSpec`）、`Private/CosmChaosVesselBody.cpp`、`Private/CosmVesselActor.cpp`（`BuildHullContactCache`、`SelectHullSupportPoints`）、`Private/CosmVesselAssembler.cpp`、`Private/CosmVesselSimulationSubsystem.cpp`、`Private/CosmContact.cpp`
- 相关内容：[F-35A SU2 气动验证](../Verification/F35A_SU2_AERO_VALIDATION_2026-12-30.md)、`Art/CF25R/f35a/README.md`

## 7. 运行时接入（2026-12-31）

- **数据结构**（`CosmVesselTypes.h`）：新增 `FCosmCollisionHull { TArray<FVector> VerticesM; double VolumeM3; }` 与 `FCosmPartPhysicsSpec::HullShapes`；新增 `HasHullShapes() / IsEllipsoid() / IsHullShaped() / HullPointsLocalM() / HullSupportM() / VolumeM3()`。`f35a` 仍保留 `SizeM`、`CenterOfMassM (0,0,-0.735)`、`InertiaDiagKgM2 (179300,95080,43460)`、三点起落架与全部气动标定不变；`HullShapes` 只替换刚体碰撞几何。
- **数据**：`Private/CosmF35ACollisionHulls.inl`（15 包、772 点、体积和 89.93 m³）由 `Art/CF25R/f35a/f35a_collision_hulls.json` 生成；`ConfigureModelGeometry("f35a")` 写入。
- **Chaos 复合体**（`CosmChaosVesselBody.cpp`）：`BuildCompound` 对 `HasHullShapes()` 的部件按凸包拆分建 15 个 `UProceduralMeshComponent`（`AddCollisionConvexMesh(Points*100)`）并 `WeldTo(Core)`；`FCosmChaosShapeInfo::MassShare` 记录每包质量份额（`hull.Volume / ΣVolume`），`UpdateMassProperties` 同步。`Frustum`/椭球同样走 `HullPointsLocalM()` 的单个凸包路径。
- **接触/支撑**：`BuildHullContactCache` 对 `IsHullShaped()` 部件展开 `HullPointsLocalM()`（F-35A 772 点）进入 `OutCorners`；`LowestZ/BottomM`、`BellyClearanceM`、`EnterChaosSurface`、`Mount` 支撑投影与 `CosmVesselAssembler::ComputeLowestPartBottomM` 统一改用 `HullSupportM()`。
- **验证**：`CosmFoundry.Part` **PASS 36/36**（含 `F35A.Catalog` 15 包/772 点/体积/支撑/镜像对称断言与 `CatalogConsistency`），`CosmFoundry.Vab` **PASS 8/8**，`CosmFoundry.AeroLab` **PASS 5/5**，`CosmFoundry.Flight.F35ALaunch + Baseline.AssemblyLaunch` **PASS 2/2**。
- **F-35A 起飞观测变化**：由于刚体最低点/支撑从原盒代理（对 +X 朝上的机体错误使用 Z 向半长）改为真实 15 包，跑道起飞日志变为 `rotate 68.1 m/s at 236 m, liftoff 104.2 m/s at 588 m (lateral -0.4 m), max pitch 12.6 deg, climb 5.1 m, fuel 8215 kg`（原 `liftoff 97.6 m/s at 509 m, fuel 8227 kg`）；质量/推力/机翼面积/MAC/三点起落架/静稳定度标定与 `F35A.Catalog/Aero/Performance/Components` 断言均保持不变。


## 9. 2026-12-31：F-35A 矢量喷口与分凸包受力

- **矢量喷口**：`f35a` 引擎改为 `GimbalRangeDeg=20.0`、`GimbalRateDegPerSec=60.0`（俯仰/偏航 ±20°，60°/s）。`FCosmPartAircraftSpec` 新增 `NozzlePivotM=(0,0,-6.95) m`，`AVessel::GetEnginePivotLocalM()` 让单件飞机的推力、力矩与结构载荷作用在模型喷口而不是机体包围盒原点，相对湿质心 `z=-0.735 m` 的力臂约 6.215 m。单件飞机不加入 `GimbalMeshIndices`，避免整机网格当作喷口旋转。
- **操纵轴**：飞机机体系 +X 为上（偏航轴）、+Y 为右翼（俯仰轴）、+Z 机头（滚转轴）；`PilotRateCommandLocal` 统一在 `UpdateEngineGimbal` 与 `StepAttitudeControl` 中映射 X=Yaw、Y=Pitch、Z=Roll。滑跑 45–70 m/s 门限内缩放矢量偏转，离地后全权限。
- **分凸包受力**：F-35A 的 17 个气动分部件（4 段机身、喷口、2 进气道、2 LERX、4 片机翼、2 平尾、2 垂尾）与 15 个碰撞凸包对应；Aero Monitor COMP LOADS 模式显示逐部件箭头/着色/排名面板与 JSON `aircraft_components`，游戏内 `cosm.Vessel.DrawAero 2` 显示逐部件箭头及标签。
- **测试**：`CosmFoundry.Part.F35A.Catalog` 断言 20°/60° 与喷口枢轴/力臂；`CosmFoundry.Flight.F35ALaunch` 断言抬头过程喷口偏转与倾斜。
