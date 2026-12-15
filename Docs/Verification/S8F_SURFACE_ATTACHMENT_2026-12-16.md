# S8f 飞行器体固连锚点 · 2026-12-16

承接 [S8d 赤道语义](S8D_EQUATOR_SEMANTICS_2026-12-16.md)、[S8e 地表锚定](S8E_SURFACE_ANCHORING_2026-12-16.md)
与 [高倍率地表附着对照](S8_SURFACE_ATTACHMENT_ANALYSIS_2026-12-16.md)。
S8e 让建筑跟着天体走，这一轮把**飞行器**也改成体固连。

## 1. 新增模块 `CosmSurfaceAttachment`

```cpp
USTRUCT() FCosmSurfaceAttachment
{
    FCosmBodyHandle Body;
    FVector BodyFixedPosM;           // 相对天体中心，体固连轴
    FQuat   BodyFixedAttitude;       // 相对天体固定系
    FVector SurfaceRelativeVelMps;   // 相对地表速度，停放时为 0
    double  CapturedUTSec;
};
```

两个纯函数：

| 函数 | 作用 |
|---|---|
| `Capture(Body, 惯性状态, period, tilt, UT, 目标地表速度)` | 惯性 → 体固连；停放直接传 0，含义是“钉在地面上”而不是“在地面上滑行” |
| `Evaluate(anchor, period, tilt, UT)` | 体固连 → 惯性：位置、速度、姿态**一次算全**，速度含 `ω × r` |

`Evaluate` 是 UT 的纯函数，所以附着状态不可能累积积分误差。

## 2. 接入 `AVessel`

| 位置 | 行为 |
|---|---|
| 休眠进入 | 首次休眠时按当前状态捕获锚点 |
| 休眠每帧 | `Evaluate` 写回 `UniPosM / UniVelMps / ManualRelPosM / 姿态`，不再做逐帧积分 |
| 唤醒任意路径 | `IntegrateManualFlight` 开头检测到 `!bLandedSleep` 即丢弃锚点 |
| `IsRestingOnGround` | 静止判据改为**地表相对速度**（扣掉自转项） |

## 3. 一个必须记住的坑

静止判据最初写成用 `FCosmBodyInfo.RotationPeriodSec` 推导角速度，结果默认配置（自转关闭）
也把天体当成在转：停放船的地表速度变成 `-ωr`（约 465 m/s），`IsRestingOnGround` 永远为假，
休眠从不触发，`CareerFirstFlight`、`LandingAndEva`、`PadToDustmoon` 三个长用例直接失败。

正确做法是用**生效角速度** `BodyAngularVelocity`（自转开关关闭时由场景子系统推成 0），
而不是目录里的自转周期。这一点已写进代码注释，避免以后再踩。

## 4. 验证

| 检查 | 结果 | 日志 |
|---|---|---|
| `CosmFoundry.Vessel.SurfaceAttachmentMath` | 通过（一个自转周期漂移 **3.6e-10 m**） | `Tests-20261216-025447.log` |
| 编辑器全量 | **160/160** | 同上 |
| Baseline + Flight（默认关闭自转） | **50/50** | `GameplayTests-20261216-024905.log` |

数学用例覆盖：停放锚点地表速度为 0；求值含 `ω × r`；四分之一周期后宇宙位置改变而
**体固连坐标不变**；一个周期回到原位；极点无自转速度；姿态随天体转、体固连姿态不变；
静止天体为恒等变换。

## 5. 自转开启时还剩什么

`cosm.PlanetRotation=1, cosm.SurfaceCorotation=1` 跑完整玩法套件：**8 例失败**
（`AssemblyLaunch`、`CareerFirstFlight`、`ColonyEndToEndWiring`、`LandingAndEva`、
`Landing.CoastForecast`、`Landing.FromParkingOrbit`、`Landing.Vacuum`、`PadToDustmoon`）。

状态模型已经自洽，剩下的全是**功能缺口**：

1. **着陆制导要匹配地表速度**：自转天体上着陆必须把水平速度降到与地面一致，
   现在只把（天体相对）速度打到 0，触地时地表相对速度就是 `ωr`；
2. **发射要继承地表速度**：停放船已有的 `ω × r` 在离地瞬间应继续存在；
3. **EVA 角色**同样要体固连；
4. **幽灵体/确认路径**仍用世界坐标判断落点。

## 6. 存档状态（重要）

锚点目前**只存在内存**。默认自转关闭时存档仍写惯性 `UniPosM/UniVelMps` + `ManualRelPosM`，
与现状一致；**在把自转默认打开之前，必须把 `FCosmSurfaceAttachment` 写进存档**，
否则读档会按惯性状态就地重新捕获，长时滑行后会错位。这一步留给下一轮和制导一起做。

## 7. 回退点

标签 `s8f-surface-attachment-20261216`。自转关闭时新路径完全不执行（`BodyAngularVelocity == 0`），
行为与改动前逐位一致；需要回退时把 `SurfaceAttachment` 分支去掉即可。
