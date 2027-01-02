# 无 SAS 单件飞机操控验证（2027-01-02）

验证对象：单件 F-35A（`f35a`，升力体 + 矢量喷口）与 F/A-18D（`fa18d`，FBW 可动翼面）。
构建：`CosmFoundryEditor Win64 Development`，日志 `GameplayTests-20270102-214949.log`。

## 场景

在 VAB 分别构建单件飞机并发射后，将其置于 Foundry-1 580 km 高度（5 km 基准高度）、
330 m/s 东向惯性速度，补偿行星自转后空气相对速度为 330 m/s，机头对准空速；
关闭 SAS、RCS、自动指令，油门 95%，收起起落架，等待 1.5 s 后依次保持：
`A`（滚转 0.6 s）→ 释放 0.4 s → `Up`（抬头 0.6 s）→ 释放 0.4 s → `Right`（右偏航 0.6 s）。

自动化用例：

- `CosmFoundry.Flight.F35ANoSasControl`
- `CosmFoundry.Flight.FA18DNoSasControl`

## 结果

| 机型 | 滚转率变化（A） | 俯仰率变化（Up） | 偏航率变化（Right） | 操纵面 / 矢量喷口 |
|---|---:|---:|---:|---|
| F-35A | **+0.508 rad/s** | +0.304 rad/s | +0.260 rad/s | 无独立可动翼面；矢量喷口峰值 X=-20.0°，Y=+8.09° |
| F/A-18D | **+0.524 rad/s** | +0.352 rad/s | +0.299 rad/s | 副翼 13.7°/-13.7°，平尾 15.6°，方向舵 13.8°；无矢量喷口（0°） |

结论：

- SAS 关闭后，两型飞机都能按输入建立并保持旋转；释放后不再被动量轮/RCS/矢量发动机主动反向消除。
- F-35A 的俯仰/偏航主要由矢量喷口提供（峰值偏转 X=-20°、Y=8.09°）；滚转由姿控执行器完成，
  该机型当前没有单独建模副翼。
- F/A-18D 的滚转由左右副翼差动提供（13.7°/-13.7°），俯仰由平尾（15.6°），偏航由方向舵（13.8°）；
  发控矢量喷口为 0°。
- 验证过程中修正：飞机处于地面接触采样带之外时清除残留的 `bAircraftGearOnGround`，
  避免高空/传送场景下轮上限制继续屏蔽俯仰与 FCS 控制。

## 复跑命令

```powershell
.\Scripts\Test\RunTests.ps1 -Game -TestFilter "CosmFoundry.Flight.F35ANoSasControl+CosmFoundry.Flight.FA18DNoSasControl"
```
