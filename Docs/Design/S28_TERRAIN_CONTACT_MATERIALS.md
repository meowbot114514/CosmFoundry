# S28 地形接触材质与多点船底接触（P0 设计）

> 范围：在不改变存档主 schema、不改变既有 `AVessel` public 签名、不引入 UE Chaos 依赖的前提下，把船腹–地形接触从“单个径向平面”推进到“按部件碰撞代理生成多点支撑 + 真实地形法线 + 可配置部件/地形摩擦参数”，并保留一键回退的旧路径。后续 P1 再演进到本地刚体/地形碰撞体。
> 设计输入：用户反馈的“触地像吸在地面”与“后续按物理层创建刚体与部件/地块摩擦参数”方向。

## 1. 为什么不是直接换 UE Chaos

当前轨道/手动飞行全部建立在双精度体相对坐标（`FCosmVesselRigidBodyState`、`ManualBodyState`、`FCosmConstraintSolver`）上，支持行星半径 2000 km 尺度、浮动原点 rebase、rails/manual 切换、时间加速和确定性自动化。直接在所有高度启用 UE Chaos 需要单精度局部物理世界、状态双向同步、256+ 部件碰撞体与时间加速策略。

因此分阶段推进：

| 阶段 | 内容 |
|---|---|
| **P0（本轮，已实现）** | 每部件碰撞代理盒角点生成船底支撑点；配合 `SampleFloor` 逐点采样 PQS/甲板高度与真实地形法线；`FCosmPartPhysicsSpec` 增加可选接触材质；`cosm.Contact.MultiPointHull` 可回退 |
| **P1（后续）** | 用多支撑点接触力矩自然拟合姿态；按地形材质层（岩石/冰/沙/海面/甲板）给出接触材质；引入硬接触/恢复系数或局部凸包–高度场窄相；去掉船底中心摩擦锚点 |
| **P2（后续）** | 近地物理气泡：由 PQS 采样生成局部高度场/碰撞网格，部件级复合刚体与连接约束（可自研双精度或局部 Chaos），分离器断开设独立刚体；残骸接入地形碰撞 |

## 2. P0 数据与接口

### 2.1 部件接触材质

`Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselTypes.h` 的 `FCosmPartPhysicsSpec` 新增可选字段（默认值保持旧行为）：

- `ContactFrictionStatic = 0.8`
- `ContactFrictionDynamic = 0.8`
- `ContactRestitution = 0.0`

默认值与既有 `FCosmContactMaterial` 默认值及旧 `MakeSoftMaterial` 的硬编码 0.8/0.8/0 一致；未配置的旧部件无需迁移，craft JSON 与存档主 schema 不变。

### 2.2 船底支撑点

- `AVessel::RebuildRecoveryCache()` 在装配/分级/断裂后重建 `HullContactCornersLocalM`：对当前级所有非着陆腿部件，用 `Instance.RelTransform` 旋转 + `Physics.GetProxyExtentM()` 生成 8 个定向碰撞代理盒角点。
- `SelectHullSupportPoints()` 以当前地形法线（P0 取本地 +Z/径向 Up）周围的 4 个对角锥方向（斜率 0.22）取每个方向的极小点，最多 4 个支撑点；对四点排序保证 `FeatureId` 稳定，暖启动相机不会错配。
- `HullContactMarginM = max(0, GroundContactClearanceM + LowestCornerZ)`：无着陆腿时保持历史 0.5 m 车底净空约定（`GetGroundContactClearanceM` 仍是 root 到接触面的距离，既有生成/存档/测试高度兼容）；有着陆腿时船腹作为备用接触不再额外加余量。
- 对外只新增 getter：`GetHullContactPointsLocalM()`、`GetHullContactMaterial()`、`GetLegContactMaterial()`、`GetLastContactPointCount()`、`GetGroundContactReachM()`（含腿时取脚尖下探距离，不含腿时等于 `GetGroundContactClearanceM()`）。
- 默认飞行器（`CreateDemoRocket`）在助推级增加 4 个 Stage 0 原版 `landing_leg`（半径 1.44 m 对角布置，`z=-12.62 m`，脚尖比发动机底低 0.62 m；共 16 部件、1 根、15 接头，湿质量 18 690 kg）；详见 [四着陆腿回归](../Verification/DEFAULT_VESSEL_LEGS_2026-12-24.md)。

### 2.3 接触流形

`AVessel::IntegrateManualFlight()` 在 S25 求解器路径中：

- **多点支撑流形（无摩擦）**：`bMultiPointHull` 时用 4 个支撑点建立 `Belly` 流形，`Belly.Material` 的总刚度/阻尼按 `1/(N+1)` 分摊（无腿净空按 `HullContactMarginM` 下移）；`Belly.Material.FrictionStatic/Dynamic = 0` 只承担法向支撑与倾倒力矩。
- **中心摩擦锚点流形（单个点）**：位于历史单点接触位置（root 平面 `RestDist`），承担法向与全部摩擦力，材质为部件平均接触材质与默认地形材质（静/动摩擦 0.8、恢复 0）按 `CosmContact::CombineMaterials` 几何平均组合。
- 为什么把摩擦单独放中心锚点：P0 初版把 4 个无滑动摩擦点同时放进一个流形时，细长火箭（底部 4 个角在 ±2.1 m × ±0.65 m，质心在接触面上方约 7 m）在软接触 + 单遍法向/摩擦顺序冲量求解下出现横向速度约 2 倍/秒指数增长（PadStability 漂移 3–20 cm）；关闭摩擦或回退单点均不出现。把摩擦集中到质心参考高度的单锚点后，横向/角速度被稳定耗散，PadStability 恢复 0.0018 cm 漂移（5 个接触点激活），同时船底 4 个支撑点仍提供多点法向分布、真实地形法线与倾倒力矩。
- **力台账**：多个船腹/锚点接触力在同一子步内求和后记为一条 hull-level `Contact` 力记录（与旧单点“每步至多一条 Contact 行”的台账契约一致，`LaunchPadCoRotation` 仍断言 `supportRows <= 1`）；求解器内部仍把逐点法向/摩擦冲量施加到刚体线/角速度与角动量。
- **着陆腿**：`Legs` 流形继续逐腿调用 `SampleFloor` 采样真实地形高度/法线/速度并承担法向支撑，材质改为 `LegContactMaterial` 与默认地形材质组合；腿点摩擦置 0，全部腿摩擦与一份法向由箭体原点、腿下探平面上的单点 `LegAnchor` 承担（与腿共享 `1/(N+1)` 总刚度，避免四腿无滑动软接触的横向指数漂移，同时保持腿压缩量不变）。四腿支撑通过 `FourLegSupport`（压缩 0.3627 m vs 期望 0.3629 m）。
- **发射台支撑**：`bHasLaunchPadSupport` 时仍走单点 root 平面（`SetLaunchPadContact`），不应用多点船底，保持 `VAB` 发射台 sleep/释放半径逻辑与基线状态不变。

### 2.4 回退开关

`cosm.Contact.MultiPointHull` 默认 **1**；设为 0 时恢复旧版单点径向船腹平面（`Belly.Material` 仍经过部件/地形材质组合，但几何为单点）。

## 3. 已知边界（P0）

- 默认地形材质仍为单一“岩石/土壤”参数（0.8/0.8/0）；尚未按生物群系/材质层（冰、沙、海面、甲板混凝土）区分，也未把 `FCosmPartPhysicsSpec.ContactRestitution` 接到软接触（软接触路径当前不施加恢复系数，硬接触路径才使用）。
- 部件接触材质按“当前级所有非腿部件 / 所有腿部件”平均，尚未逐接触点组合；多点支撑用代理盒角点近似圆柱/圆锥船底，尚未使用凸包/高度场窄相。
- 部件–部件碰撞仍只用于飞行器/残骸胶囊碰撞；残骸–地形碰撞未接入；真实刚体物理气泡（P2）尚未实现。
- 本轮基线/回归：Landing 12/12 通过，其中 PadStability 明确断言 `GetHullContactPointsLocalM().Num() >= 4` 与 `GetLastContactPointCount() >= 4`；`HullContactMaterial` 验证部件接触材质平均与 `CosmContact::CombineMaterials` 组合结果。

## 4. 验证

- `CosmFoundry.Flight.Landing.PadStability`（多点支撑、稳定漂移 0.0018 cm、1 次接触事件）
- `CosmFoundry.Flight.Landing.HullContactMaterial`（部件静/动摩擦/恢复系数进入 `GetHullContactMaterial/GetLegContactMaterial`，代理盒 4 个船底支撑点，部件与默认地形几何平均组合）
- `CosmFoundry.Flight.Landing.FourLegSupport`（腿接触材质 + 船腹备用接触不抢载）
- `CosmFoundry.Flight.Landing.SlopeSupport` / `TouchdownTakeoff` / `GuidedTouchdownTakeoff` / `CoastForecast` / `RepeatImpact` / `HardContact` / `Atmosphere` / `Vacuum` / `FromParkingOrbit`
- `CosmFoundry.Flight.LaunchPadCoRotation`（发射台释放后多点接触仍保持每步至多一条 Contact 力记录）
- 全量 Editor/Baseline/Flight/Rendered/Monitor/ManualScale 见 [P0 验证](../Verification/TERRAIN_CONTACT_P0_2026-12-24.md)。
