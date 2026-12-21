# 2026-12-21 分部件物理交接

接续 [12 月 20 日交接](DEVELOPMENT_HANDOFF_2026-12-20.md) 和 [S12 设计](Refactor/PART_RIGID_BODY_S12.md)。本轮起点为 `1687c28`，分支 `s0/correctness-20261213-042954`。以下各步在同一开发工作区实施，尚未提交。

## 步骤 1 · 幸存机体权限

`ApplyStats` 在装配、分级和断裂重建时刷新指令部件状态。`CanOperateAfterDamage` 对受损机体检查指令部件与实时供电。触地仍执行一次安全停机，后续控制、分级和制导按幸存状态判断。电力结算、通信供电和已对接资源流与撞击历史分离。回收资格和软着陆判定保留原有事故规则。

先前误区是只看断裂瞬间的能力日志。验证还应覆盖下一帧、读档、油门恢复及无指令舱的情形。当前仍共享整船电力和级燃料，没做断线或管路隔离。

## 步骤 2 · 断裂守恒

移除 ACosmDebris 初始化中的随机速度和自旋，断裂件以物理质心而非外观枢轴计算速度，继承原角速度。幸存体速度按新旧质心差修正。气动失效延到接触子步结束，防止局部积分变量覆盖拆分结果。检查 CosmFractureConservation 的 massErr、momentumErr、angularErr 和 ok，参考系为随原质心平移的非旋转系。1e-8 是瞬时拆分诊断目标，分母下限为 1 个对应 SI 单位。烧蚀质量、已对接组合体和后续碎片碰撞仍需专项验证。

## 步骤 3 · 动态载荷对照

手动积分每步先清零推力，再于发动机力矩确定后捕获。发动机、RCS 喷口、气动面和腿部反力都以装配根节点为局部原点，按实例记录。RCS 使用分配器的实际喷口比例及供油时间，气动按暴露阻力面积分配整船合力，仍为近似。结构对照使用当步实际引力、质心差分加速度、角加速度、向心项、各部件惯量和外力矩。保持旧断裂判据，未把新旧力重复施加。

注意未独立分配机腹穿透修正、姿控轮、伞及翼面升力。闭环未按刚度分配，不能把影子载荷数值直接当作破坏极限。

## 步骤 4 · 验收与再次接触

首次 120 Hz 专项发现 HardContact 仍断言撞击必须断电。该装配从起飞就没有电力总线，按旧兼容语义可继续发出指令。改为检查指令舱仍在、所有发动机已脱落、不可回收和实际拆分误差。DamagedRestart 增加真正带电池的探测器耗尽与充电对照。撞击历史不再阻止下一次独立高速触地，沿用连续接触去抖。尚未放开气动或过热失效后的逐帧重复破坏。

## 步骤 5 · 受损姿态权限与回归

受损后的姿态操控另查反作用轮、带燃料的 RCS 或正在工作的摆角发动机。加入 RepeatImpact 复现已有撞击历史的装配再次高速接地，同时检查实际断裂误差。四腿测试检查受力记录对应四个不同的部件实例。

## 步骤 6 · 本地验证与复现

工作区为 `C:/Users/meowb/.codex/worktrees/pr5-current-dev/CosmFoundry`。`Saved/Logs` 内的报告只在本机存在。首轮因 HardContact 旧断言失败，中断了当时的玩法套件。以下只记录改过测试和二次触地逻辑后的构建。

- `Build-CosmFoundryEditor-Development-20261221-192734.log` 编译成功。`Tests-20261221-193050.log` 编辑器 168/168，包括非轴向均匀引力下的零内力与外加力偶方向。
- `S124FinalTrace.log` 带渲染、120 Hz、`-CosmImpactTrace`，6/6。FourLegSupport 四个不同足端均有记录，压缩 0.3627 m，理论 0.3629 m。PadStability 481 个样本、漂移 0.0021 cm、一次接触。
- HardContact 实测拆分前后均为 18258.514 kg，质量相对误差为零，线动量相对误差 1.30e-14，角动量相对误差 5.23e-15。RepeatImpact 用带旧撞击历史的飞行器再次触地，误差分别为 0、2.60e-11、1.28e-11。LocalFracture 的 900 kg 热断裂也通过。三者属于瞬时审计，不能推断整个残骸寿命期都守恒。
- DamagedRestart 将有撞击历史的系统状态恢复到完好装配，验证跨帧推力、停机后清零、无指令舱的禁止点火及真实电池供电变化。尚需构造真实断裂后仍保有发动机和油路的整船存读档场景。

```powershell
.\Scripts\Build\Build.cmd -UseUBA -EngineRoot E:/UE/UE_5.8
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -TestFilter CosmFoundry
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -Game -TestFilter CosmFoundry.Baseline+CosmFoundry.Flight
.\Scripts\Test\RunTests.cmd -EngineRoot E:/UE/UE_5.8 -RenderedGame -TestFilter CosmFoundry.Flight.DamagedRestart+CosmFoundry.Flight.LocalFracture+CosmFoundry.Flight.Landing.FourLegSupport+CosmFoundry.Flight.Landing.HardContact+CosmFoundry.Flight.Landing.PadStability+CosmFoundry.Flight.Landing.RepeatImpact
```

最后一条为常规渲染回归。复现 120 Hz 专项时直接使用 UnrealEditor-Cmd 的 `-Deterministic -FPS=120 -CosmImpactTrace -game -RenderOffscreen`，测试筛选同上。检查 `CosmShadowLoads`、`CosmSurvivorCaps`、`CosmFractureConservation` 三组日志。

## 步骤 7 · 转移捕获姿态回归

关机推力清零后，InterplanetaryWindow 在进入 Ceria 捕获时停在约 95.52° 误差，零油门、零引擎摆角力矩。复现日志 S124Align.log。原反作用轮按剩余动量同时限制正反方向，并要求所有轴都空闲才卸载。改为逐轴卸载，反向制动可用额定扭矩，同向仍受容量限制。增加饱和制动与异轴卸载测试，保持零推力时无摆角力矩。
