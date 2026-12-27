# Aero Lab 第二阶段交接与能力边界

基线为 `feature/aerolab` 的 `ce66e5d`，2026-12-27，UE 5.8 Win64 Development。本文面向接手开发和验收的人员。界面说明见[风洞使用指南](../Design/AERO_LAB.md)，现行气动假设见[逐部件气动设计](../Design/VESSEL_AERO.md)。

**当前可以判断给定来流下的载荷、静稳定趋势和短时自由转动。实飞翻转时刻、可控性、结构安全和再入生存性仍需在飞行场景验证。** 建议先补齐试验记录和终止状态，再扩展动力学。下文待办均为建议，未计入已交付功能。

## 1. 十分钟复现基线

1. 在沙盒进入 VAB，保留默认火箭，点击 CM / CP 旁的 **AERO LAB**。确认 Foundry-1、基准面高度 5 km、Mach 0.8、初始攻角 6°、侧滑和滚转 0°、满油、第一阶段、FLIGHT 12 g。
2. 点击 **RELEASE 5s → PIN RUN**。先释放再固定，才能保存动态曲线。点击 **TEST ADAPTERS**，确认八件参考箭体显示四段直径。检查静态结果，再点 **3D VIEW → RELEASE 5s**。
3. 点击下方时间图横轴约 56% 处。黄色游标、载荷表和三维姿态应对应 2.8 s，玫红色曲线仍代表原火箭。拖动视角应只改变投影，不改变采样值。
4. 点击 **EXPORT CSV**，检查 `Saved/AeroLab/`。回到 **SWEEPS**，循环切级并观察剩余件数 8 → 6 → 4 → 2。点击 **VAB DESIGN** 回到原设计。关闭面板再打开应保留基线，退出机库后应清除。

| 检查点 | 参考结果 | 证据 |
|---|---|---|
| 变径试件初始状态 | 动压 21.373 kPa，阻力 91.465 kN，升力 33.000 kN，俯仰力矩 +209.523 kN·m，俯仰裕度 −1.54 D | [静态 CSV](../Verification/AeroLabAdapters.csv) |
| 跨音速扫描 | Cd 在 Mach 1.05 附近达到约 0.479 | [扫描图](../Verification/AeroLabAdapters.png) |
| 释放 2.8 s | 展开攻角 53.88°，角速度模长 53.63°/s | [实机截图](../Verification/AeroLab3D.png) |
| 释放 5 s | 展开攻角 245.13°，角速度模长 84.15°/s，全程 601 个样本 | [动态 CSV](../Verification/AeroLabRelease.csv) |

这些数值只适用于上述工况和构型。245.13° 表示穿越 ±180° 后连续展开的角度。该试件初始裕度为负，释放后发散符合预期。改动模型后如需更新样例，应先解释差异并保留前后数据。

## 2. 能力边界和最容易误读的结果

| 范围 | 当前行为 | 验收时注意 |
|---|---|---|
| 试件与分级 | 使用机库已连接部件，按阶段过滤。燃料百分比统一作用于保留的贮箱 | 不带入在轨补给、乘员和货单质量、停靠客船、烧蚀或已损伤状态。阶段切换没有分离冲量 |
| 静态气动 | 共用天体大气采样和飞行求解器。Cd 扫描 Mach 0.05–6，Cl、Cm 扫描攻角 −30° 至 +30°，各 61 点 | Mach 网格不等距。真空清空曲线，零速仍可扫描其他 Mach。FLIGHT 按合力限制 12 g，查看原始峰值要切 RAW |
| 参考量 | S 取最大非翼部件直径 D 的圆面积，纯翼面使用总翼面积。Cl 为有符号投影，Lift 为合升力大小 | 跨级后 S、D 可能改变。比较系数时一起核对绝对载荷、来流和参考量 |
| 压心与裕度 | 蓝色 CP 是受力模长加权位置。俯仰裕度来自当前滚转平面、零侧滑、±2°、无限幅的差分响应 | CP 不能替代逐件力矩求和。VAB 顶栏另用满油、Mach 0.30、双轴较小裕度。点击动态时间点后小扰动裕度仍属于初始试验 |
| 自由转动 | 固定质心空速、气流方向和环境，从零角速度开始，按湿质量惯量张量和逐件气动力矩积分三轴转动 | 不积分平动和轨迹，不含重力驱动的速度变化、发动机、SAS、RCS、开伞、燃耗、热损伤或断裂。五秒图只能说明该条件下的响应 |
| 数值保护 | 默认 120 Hz，中点积分。半步或整步角速度无效，或预计单步转角超过 0.15 rad 时提前停止并显示 STEP LIMIT | 提前停止不能判为物理失稳。仅做过双部件试件 0.1 s 的 120/240 Hz 对照，攻角差小于 0.25°。大侧滑下俯仰投影退化，不能只看展开角 |
| 三维与流线 | 隔离预览场景复用部件网格，正交渲染目标 880×440。蓝色标记沿投影包络绕行，绿色箭头表示投影力 | 流线没有求解速度场、压力、湍流、尾流或激波。标记速度无物理单位。部件箭头按峰值非线性缩放，默认只画当前页 |
| 几何与接触 | 气动遮挡采用方向采样和单个主要遮挡件。变径件按等质量实心圆台计算惯量，接触凸包由两圈各 32 点构成 | 不模拟内孔穿越、多遮挡件联合覆盖或局部应力。风洞不运行 Chaos 接触。详见[变径件](../../Art/CF25R/ADAPTERS.md)和[固定翼面](../../Art/CF25R/FINS.md) |
| 对比和导出 | 仅保留一组基线。CSV 用空行分段，包含当前试件初始工况、初始逐件载荷、静态扫描和可选响应序列 | 选中 2.8 s 后导出的逐件表仍是初始值。时间段只有时间、展开攻角、侧滑和角速度模长。基线须另存，文件未记录提前停止原因 |
| 规模与生命周期 | 三维和释放均最多 512 个活动件，超限保留二维静态。打开期间临时隐藏 UE 全局屏幕调试消息，关闭时恢复 | 512 是实现保护值，未建立性能保证。未验收万件连续拖动、打包版、全部显卡和多世界并存 |

## 3. 修改入口

| 位置 | 责任及修改约束 |
|---|---|
| [CosmVabSubsystem.cpp](../../Source/CosmFoundry/Private/CosmVabSubsystem.cpp) | OpenAeroLab、CloseAeroLab、RemoveUI 管理设计、界面和基线生命周期。保留空设计拒绝、发射互斥及调试消息恢复 |
| [CosmAeroLab.h](../../Source/CosmFoundry/Private/CosmAeroLab.h) / [实现](../../Source/CosmFoundry/Private/CosmAeroLab.cpp) | Evaluate、Release、ReadSample、Csv 和 MakeReducerStack。几何缓存按级段复用，切换设计必须重建。ReadSample 对初始快照副本调用，避免累计旋转 |
| [SCosmAeroLab.cpp](../../Source/CosmFoundry/Private/SCosmAeroLab.cpp) | Refresh 清除旧响应，Hold 保存曲线，Seek 选择时间，Export 拼接动态段。避免把物理规则写进 Slate |
| [CosmAeroView.cpp](../../Source/CosmFoundry/Private/CosmAeroView.cpp) | 隔离场景、材质、姿态投影和相机。首帧后有材质预热重拍，后续只在视角或姿态变化时重拍 |
| [CosmVesselAero.cpp](../../Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp) / [CosmInertia.h](../../Plugins/CosmVessel/Source/CosmVessel/Public/CosmInertia.h) | 飞行与风洞共用几何、升阻力、遮挡、角速度来流、限幅及惯量运算。调整后同时复跑飞行场景 |
| [CosmAeroLabTests.cpp](../../Source/CosmFoundry/Private/Tests/CosmAeroLabTests.cpp) | 数值、装配、凸包、基线和离屏交互回归。日志在 Saved/Logs，报告在 Saved/TestReports，截图在 Saved/Screenshots |

## 4. 建议开发顺序

### P0 让试验可追溯

- [ ] 给 FResponse 增加实际采样率、持续时间、终止原因和末个有效样本。Seek 当前写死 120 Hz，改为按记录的时间查找最近样本。CSV 加入版本、试件标识、限幅状态和终止信息，保留旧字段。
- [ ] 把初始逐件表与游标时刻逐件表明确分开。基线保存完整工况、S、D、级段和设计标识，比较不同天体、空速、侧滑或限幅时给出提示。避免刷新后仍显示旧数据。
- [ ] 将 12 g 限幅和当前质量分布核算收敛到共享入口，避免 Evaluate、Release、ReadSample 与飞行实现漂移。

**完成条件**　120/240 Hz 都能准确定位 2.8 s。提前停止的曲线不补零，文件可区分真空、数值保护和完整释放。重新读取文件后能按作用点和力向量复算所选时刻合力与力矩。保留现有样例精度检查，其他尺度采用绝对和相对误差组合。

### P1 扩展动态验证和大构型性能

- [ ] 用前置翼、后置翼、非对称翼、变径试件和分级残体覆盖恢复、发散、侧滑耦合及近奇异姿态。比较 60/120/240 Hz 的完整时间序列、峰值、首次越界时刻和四元数误差。
- [ ] 分别记录 32、128、512、513 和 1000 件的几何重建、静态扫描、释放、相机重拍与帧耗时。重点复查 512→513 回退及重新切级。先测量，再决定是否放宽限制。
- [ ] 若同步扫描阻塞界面，把部件数值复制为只读快照后调度计算。结果绑定设计版本和工况，过期结果丢弃。预览组件、UObject 访问和 Slate 更新留在游戏线程。

**完成条件**　给出同机复测数据和误差表，界面能取消旧试验。快速切换设计、关窗或退出 VAB 后不出现过期曲线、残留相机或调试消息状态泄漏。

### P2 独立增加实飞对照模式

- [ ] 保留固定来流基准。新模式先接入平动、重力、星球自转和沿路径采样，再逐项加入动力、控制、燃耗、热损伤与分离。每一步都与同初态的飞行记录对照。
- [ ] 先用无控滑行对齐空速、动压、角速度、质心和力矩，再比较 SAS 和推力。对接组合体需要同步客船质量、刚体惯量与遮挡。
- [ ] 若需要定量流场，单独定义边界条件、网格收敛和验证数据。继续把现有蓝色引导线标作示意，避免把其形状用于受力或热流判定。

## 5. 复验命令与记录

在项目根目录运行 PowerShell。使用项目脚本能识别的 UE 5.8 安装，或设置本机的 `UE_5_8_ROOT`。运行前确认 Git LFS 模型已就位。

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.AeroLab+CosmFoundry.Vab+CosmFoundry.Part.Aero+CosmFoundry.Orbital.AtmosphericLayers"
.\Scripts\Test\RunTests.cmd -RenderedGame -TestFilter "CosmFoundry.Rendered.AeroLab+CosmFoundry.Rendered.VabEditor"
.\Scripts\Test\RunTests.cmd -Game -TestFilter "CosmFoundry.Baseline.Vab+CosmFoundry.Baseline.LegacyCraft+CosmFoundry.Flight.RigidBody.AdapterCompound"
```

基线提交记录为编辑器全量 263 项、离屏 2 项、VAB 与旧设计游戏回归 3 项通过。上方最后一条额外包含连接器刚体专项，不等同于原三项。运行后检查脚本退出码和日志中的 `TEST COMPLETE. EXIT CODE: 0`，再核对截图与导出数值。当前文档变更仅复核仓库文件、测试入口和已保存数据，未重新编译或运行 UE。
