# 参考文档对照：高倍率下的地表附着 · 2026-12-16

对照材料：`高时间倍率下星球表面飞行器精度保障_研究与设计参考.md`（独立设计参考，914 行）。
本文只做**对照分析**，不改代码；结论写成可直接执行的设计。

## 1. 文档主旨

一句话：**稳定着陆的飞行器不是"停在世界坐标里的刚体"，而是"固定在一个持续旋转、持续平移的星球参考系中的对象"。**

由此推出的硬要求：

1. 着陆稳定后转成**体固连锚点**，锚点是权威状态；
2. 每次求值都用**同一个 UT** 解析出惯性位置、姿态、速度（不能逐帧累加自转角）；
3. 位置、速度、姿态必须**一起转换**（速度含 `ω × r` 项，不能只旋转位置）；
4. 附着期间**不跑刚体积分**、不累积待追时间；
5. 起飞/碰撞/点火是**离散事件**，要在同一 UT 上无跳变地切回动态；
6. 存档存**体固连锚点**，不存 World Transform；Actor 只是表现层。

## 2. 与当前实现的关系

| 文档要求 | 当前实现 | 判定 |
|---|---|---|
| 自转是 UT 的纯函数 | `FCosmBodyRotation::Evaluate(period, tilt, UT)`，S8d 起赤道定义系只用 `Tilt` | **符合** |
| 权威状态用双精度、与表现坐标分离 | `UniPosM/UniVelMps` 双精度 + `UCosmOriginSubsystem` 浮动原点，表现层是 Actor | **符合** |
| 附着期间不跑积分、不欠时间债 | `bLandedSleep` 在高倍率 + 静止时冻结手动积分，只按 UT 平移 | **符合** |
| 地表设施用体固连锚点 | S8e：`ACosmConstructionSite` 每帧按行星变换重投影 | **符合** |
| 飞行器用体固连锚点 | `ManualRelPosM` 是**惯性轴**矢量，休眠时只加天体平移、不乘 `R_BI` | **不符合** |
| 静止判据基于**地表**速度 | `IsRestingOnGround` 判的是 `UniVelMps.SizeSquared() < 4`（惯性速度） | **不符合**，正是文档第 13 节点名的错误 |
| 姿态随天体转 | 休眠只写位置与速度，`SetActorRotation` 不动 | **不符合** |
| 完整状态变换（位置+速度） | `FCosmBodyFrame` 只有位置往返 + 独立的 `SurfaceVelocityMps` | **部分**，没有单一 6D 入口 |
| 存档存体固连锚点 | 存档是惯性 `UniPosM/UniVelMps` + `ManualRelPosM` | **不符合**（自转开启后旧档会错位） |
| 显式状态机 | `bOnRails` + `bLandedSleep` + `bTouchingTerrain` 三个布尔，语义隐含 | **部分** |
| 事件驱动限速 | 有节点点火事件与转移链路；进入大气/触地/SOI 仍主要按高度与轨道判断 | **部分** |

## 3. 关键差距：休眠锚点在惯性轴上

`CosmVesselActor.cpp` 休眠分支（约 1947–1978 行）：

```cpp
if (bLandedSleep)
{
    ...
    LastStateUniverseTimeSec += DeltaSeconds;
    UniPosM = RestInfo.UniPosM + ManualRelPosM;   // ManualRelPosM 是惯性轴矢量
    ...
    RestVelocityMps = (corotation && ω>0)
        ? FCosmBodyFrame::SurfaceVelocityMps(UniPosM, RestInfo.UniPosM, ω) : 0;
    UniVelMps = ManualRelVelMps = RestVelocityMps;
    return;
}
```

后果链条：

1. 天体自转时，`ManualRelPosM` 方向在惯性空间固定 → **地面从飞船脚下转走**，飞船看起来每自转周期绕星球一圈；
2. 与此同时 `UniVelMps` 被写成 `ω × r`（赤道约 465 m/s）→ **位置不动、速度非零**，状态自相矛盾；
3. 这个非零速度会让 `IsRestingOnGround` 的 `UniVelMps.SizeSquared() < 4` 判据在唤醒后立刻失败 → 一旦倍率降回 4x 以下，飞船带着 465 m/s 的假速度进入积分。

文档第 3.4 节最后一句正是这个：**"不能直接用惯性速度大小判断飞行器是否静止在地表。"**

这也解释了 S8d 记录的实测：`cosm.PlanetRotation=1` 时两条着陆用例（`FromParkingOrbit` 22.5 m / 28 m/s、`Vacuum` 3.48 m / 7 m/s）失败——着陆瞬间地面已经在转，制导还在按惯性系追一个固定方向。

## 4. 与刚完成的 S8d / S8e 的关系

- **S8d** 解决了"赤道定义系不能含自转相位"，正好是文档第 5 节要求的"自转是 UT 的函数"；
- **S8e** 把建筑锚点改成体固连，正好是文档第 8 节"地表设施锚定"；
- 缺的是同一套东西用在**飞行器**上——也就是文档第 6.1 节的 `SurfaceAttached`。

也就是说：文档不是给了一个新方向，而是把 S8 已经在走的路线补完了最后一段，并且明确了它的验收标准。

## 5. 落地方案（S8f 提案）

### 5.1 数据结构

```cpp
struct FCosmSurfaceAttachment
{
    FCosmBodyHandle Body;
    FVector BodyFixedPosM;        // 相对天体中心，体固连轴
    FQuat   BodyFixedAttitude;    // 相对天体固定系
    FVector SurfaceRelativeVelMps;// 稳定时应≈0
    double  CapturedUTSec;
};
```

`AVessel` 持有 `TOptional<FCosmSurfaceAttachment>`；`bLandedSleep` 由它派生。

### 5.2 三个纯函数（先写测试）

| 函数 | 语义 |
|---|---|
| `CaptureAttachment(BodyFixedPos, Attitude, RelVel, UT)` | 惯性 → 体固连，捕获锚点 |
| `EvaluateAttachment(Attachment, UT)` → `{PosI, VelI, QuatI}` | 体固连 → 惯性，**位置、速度、姿态一起算** |
| `ReleaseAttachment(Attachment, UT)` → 惯性初值 | 唤醒用，含 `ω × r` 与 `v_C` |

`FCosmBodyFrame` 增加 `BodyFixedToInertialState` / `InertialToBodyFixedState`（6 分量），
把现在分散在休眠分支里的 `ω × r` 收进一个入口。

### 5.3 接入

1. 休眠：捕获锚点，之后每帧只用 `EvaluateAttachment(anchor, UT)` 写 `UniPosM/UniVelMps/姿态`；
2. 唤醒（油门 > 0、RCS、碰撞、结构破坏、指令）：`ReleaseAttachment` 给积分器初值，
   **同一 UT** 生效，先转换再启用物理（文档 7.2）；
3. 静止判据改成体固连速度：`|u^B| < 0.5 m/s` 且 `|ω_body| < 阈值` 且接触持续 N 秒；
4. 存档：新增 `SurfaceAttachment` 可选字段（旧档无此字段 → 按当前惯性状态就地捕获，兼容）；
5. 姿态：附着期间 `q_IV = q_IB(t) · q_BV`，其中 `q_BV` 不变。

### 5.4 验收（直接采用文档第 12 节矩阵）

| 类别 | 用例 |
|---|---|
| 数学 | 体固连↔惯性往返（位置/速度/姿态）；赤道 vs 极点；一个自转周期回到同一体固连坐标 |
| 倍率一致性 | 同一锚点分别以 1x/10x/100x/1000x 跑到同一 UT，位置、速度、姿态差在容差内 |
| 切换连续性 | 捕获前后、唤醒前后位置与惯性速度连续；起飞不丢 `ωr`；重新着陆生成新锚点 |
| 长期 | 多个自转周期无漂移；暂停/改倍率不影响同一 UT 的状态；原点重基前后权威状态不变 |
| 存档 | 卸载重载后锚点一致；旧档（无锚点字段）就地捕获后行为不变 |

### 5.5 预期收益

- `cosm.PlanetRotation=1` 下的着陆失败会从"功能缺口"降为"制导需要匹配地表速度"这一条，
  因为飞船与地面的相对运动终于自洽；
- 高倍率下落地船不再有积分误差积累（本来就没有），也不再有"位置/速度矛盾"；
- 自转默认开启的路径变成：S8f（飞行器附着）+ 制导地表速度匹配 + 基线重录。

## 6. 外部资料对照

- KSP 的两级倍率是文档引用的行为参考：Rails Warp（最高 100,000×，停物理、按轨道推进）与
  Physics Warp（最高 4×，继续物理）。我们现在的 `>4.01` 冻结手动积分、其余夹到 warp index 3，
  与该行为一致，见 [kRPC Time Warp 文档](https://krpc.github.io/krpc/latest/user-guide/time-warp.html)。
- SPICE 把框架变换分成 `PXFORM`（3×3 位置）与 `SXFORM`（6×6 状态），后者是把
  地面站状态从 Body-Fixed 转到 J2000 的标准做法——正是文档第 4.2 节所说
  "位置旋转不等于状态变换"，见 [SPICE PCK/Frames 说明](https://naif.jpl.nasa.gov/pub/naif/toolkit_docs/C/req/pck.html)
  与 [FRAMES Required Reading](https://naif.jpl.nasa.gov/pub/naif/misc/toolkit_docs_N0059/C/pdf/individual_docs/frames.pdf)。
- 天体姿态用"极轴 RA/DEC + 本初子午线 W 随时间"的参数模型，与我们 `Evaluate(period, tilt, UT)`
  的定点模型同构，将来要加进动/章动时只需替换模型，不动调用方。

## 7. 结论

文档与当前实现**方向一致、颗粒度更细**。我们已经具备它的三块地基
（UT 纯函数自转、双精度权威状态与浮动原点分离、附着期不积分），
缺的是把飞行器的**锚点从惯性轴改成体固连**，以及随之而来的姿态、速度、存档与判据。
这部分不改写引擎架构，属于 S8 的自然收尾；建议作为 S8f 单独一轮做，验收直接用文档第 12 节的矩阵。
