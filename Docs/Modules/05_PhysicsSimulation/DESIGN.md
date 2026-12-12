# 05 · Physics & Simulation — 技术设计

> 状态：Beta  
> 关键代码：  
> `Plugins/CosmOrbital/Source/CosmOrbital/Public/CosmKepler.h`  
> `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmKepler.cpp`  
> `Plugins/CosmOrbital/Source/CosmOrbital/Public/CosmLambert.h`  
> `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmOrbitSubsystem.cpp`  
> `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`  
> `Source/CosmFoundry/Public/CosmManeuverNode.h`

## 1. 天体与 SOI

```text
FCosmBodyRecord
  ├── Handle / Parent
  ├── Elements (FOrbitalElements)
  ├── GM / SOIRadiusM / SurfaceRadiusM / VisualRadiusM
  ├── PlanetDef / Actor
  └── CachedUniM / CachedUniVelMps
```

- 每个天体围绕父体做二体解析传播：

```text
SolveState(Elements, ParentGM, UniverseTime) -> PosM, VelMps
Absolute = ParentAbsolute + Relative
```

- `FindSOIBody(UniPosM)`：从根开始找最深包含点的 SOI。
- `CalcGravityMps2`：只取当前 SOI 天体的 `-GM * r / |r|^3`。
- 每 tick 先解析天体位置，把焦点 SOI 天体位置提交给 `UCosmOriginSubsystem`。完成 frame drag 和 rebase 后，再用最终映射更新注册的行星 Actor。

## 2. Kepler

`CosmKepler::StateToElements`：

- 由位置/速度求角动量、偏心率矢量、半长轴、倾角、升交点、近点角、真近点角。
- 支持椭圆 `e < 1`、双曲 `e > 1`。

`SolveState`：

- 椭圆：平近点角 → 偏近点角（Newton）→ 真近点角 → 位置/速度。
- 双曲：双曲平近点角 → 双曲偏近点角 → 位置/速度。
- 失败返回 false；调用方回退 manual/拒绝。

## 3. 飞船双模式

```text
rails:
  Position/Velocity = f(RailsElements, ParentGM, UniverseTime)
  collision off, warp up to 10000x

manual:
  ManualRelPosM / ManualRelVelMps (body-relative, double)
  gravity + thrust + drag + lift + contact
  fixed substeps; warp locked 1x
```

切换：

- 高于大气顶 + `EnterRailsMarginM=10 km` → 进入 rails。
- 低于大气顶 + `LeaveRailsMarginM=5 km` → 离开 rails。
- 滞回带避免阈值抖动。

## 4. SOI 重根

进入新 SOI：

```text
RelPos = AbsPos - NewBodyPos
RelVel = AbsVel - NewBodyVel
StateToElements(RelPos, RelVel, NewBodyGM)
```

如果新 SOI 下是双曲且无法稳定 rails，切 manual 体相对积分。

关键：旧父体的速度/位置不能混入新 SOI 的相对状态；`UCosmOriginSubsystem::SetFrameBody` 也必须在 handle 变化时重置 frame drag。

## 5. 机动节点与有限点火

`FCosmManeuverNode`：

```text
TimeSec
DeltaVProgradeMps / DeltaVNormalMps / DeltaVRadialMps
```

- 规划：基于当前轨道/前一个节点结果，计算预测轨道。
- 执行：按推力、质量流率、Isp 计算点火时长；在节点时间窗口内持续施加推力。
- 节点链：多阶段（出发/中段/捕获/圆轨），每阶段完成后恢复后续节点。

自动转移：

1. LCA 路线拆分（Local/Sibling/ParentReturn）。
2. Lambert/相位窗求出发/到达速度。
3. 生成出发节点、捕获节点、圆轨节点。
4. 有限点火执行；不调用 `SetUniverseTime`，不直接写最终轨道。

## 6. 气动/热/结构/姿态

- 姿态由力矩驱动（摆角/CMG/RCS/气动），SAS 只产出目标姿态；方案见 [整箭力矩操控](ATTITUDE_CONTROL.md)。
- `CosmVesselAero::Solve`：零件气动盒、遮挡、攻角、升力/阻力、压心、接头载荷。
- 再入热：`HeatFluxWm2` / `HeatTempK` 随动压/速度上升；超过阈值警告/失效。
- 结构：`bStructuralFailure`、`LastStructuralWarningTime`；接头强度近似。
- 地面接触：`SetGroundContact(GroundRadiusM, RootClearanceM)`，临界阻尼弹簧/阻尼器，固定子步。

## 7. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| SOI 重根混入旧父速度 | 轨道瞬间改变/逃逸 | 体相对重算 + handle 保护 | 自动化 SOI 测试 |
| rails/manual 阈值抖动 | 模式反复切换 | 10 km/5 km 滞回 | 观察日志/加测试 |
| 高倍速 manual | 积分爆炸 | 强制 1× | 保持 |
| 节点执行超调 | 轨道偏差 | 有限点火 + 进度 Δv | 闭环修正 |
| 接触穿透 | 穿地/弹飞 | 弹簧 + 快速下降 guard | 精确碰撞/子步 |
| 气动/热失控 | 解体/数值溢出 | 阈值/失效 | 更完整模型 |

## 8. 验证方式

自动化：

```text
CosmFoundry.Orbital.KeplerRoundTrip
CosmFoundry.Orbital.HyperbolicRoundTrip
CosmFoundry.Orbital.LambertTransfer
CosmFoundry.Orbital.SoiRerootMath
```

Smoke：

```powershell
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

期望日志：

```text
CosmAuto: start target=Dustmoon routeSteps=1
CosmAuto: local lambert node dV=...
CosmSmoke: AutoTransfer PASS target=Dustmoon phase=1
```

## 9. 已知缺口

1. **n-body**：只有单 SOI 二体；多体扰动/拉格朗日点未支持。
2. **碰撞/关节**：飞船不是 Chaos 关节刚体；分离/对接是简化拓扑。
3. **热模型**：再入热是近似，没有材料分层/烧蚀。
4. **确定性**：manual 积分未声明固定步长/可重放。
5. **气动**：没有跨音速/激波/真实翼型。
6. **自动转移**：主路径已去除 teleport，但旧调试命令仍可写时间/状态。
