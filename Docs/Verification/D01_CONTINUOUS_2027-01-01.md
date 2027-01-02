# D01 连续对接验证

## 先试一次

在工程根目录运行。测试启动前，脚本检查独立的 Aero Monitor 与 Flight Monitor 是否处于实时跟随状态。

```powershell
.\LaunchGame.cmd dock -BuildFirst
.\LaunchGame.cmd dockmanual
.\LaunchGame.cmd dockfar
```

快速启动菜单的 27、29 和 28 分别对应这三条路线。三者都使用沙盒、内置任务和有限燃料。进入世界约 5 秒后，脚本从机库载入 `cosmfoundry.base:d01_dock`，准备两艘同构上面级、选定被动目标、启用 RCS、绑定 D01。`dock` 与 `dockfar` 启动自动对接，之后由游戏飞控执行；`dockmanual`（`-CosmDockManual`）立即以 `Manual control` 中止引导，保留 SAS 稳定、RCS 开启和 75 m 初始间隔，交给玩家手动接近。

| 入口 | 初始条件 | 用途 |
|---|---|---|
| `dock` | 220 km 轨道，端口相隔 75 m，初始姿态相对 | 练习最后接近和补给 |
| `dockmanual` | 同 `dock`，但引导已中止，SAS 稳定 | 手动 RCS 接近、对准与锁定 |
| `dockfar` | 两条圆轨道分别高 220 km 和 223.5 km，相位差 0.008 rad，船间约 18.1 km | 观察出发点火、滑行、匹配速度和 RCS 交接 |

按 `0` 切换控制面板，查看 **RENDEZVOUS & DOCKING**。练习入口已展开该区域。可通过 **STOP APPROACH** 中止飞控。**CANCEL D01** 只停止任务计分。不要在对接途中关闭 RCS 或接管目标船。

1. 近距确认端口间距、端口速度和法向夹角。端口速度计入两船的旋转速度。接近阶段先在等待点对准，再进入最终接近，闭合指令最多 0.28 m/s。
2. 出现 **DOCKED** 后保持连接直到 30 个模拟秒倒计时结束。两船原参考点相隔约 70 m 仍可锁定，判断依据是两端口位置。
3. 等任务进到第 4 步，点击 **TAKE 100 kg** 或 **SEND 100 kg**。接收船需有剩余容量，净调拨量达到 100 kg 后才进入第 5 步。未锁定时面板上的调拨操作针对本船级间油箱。
4. 点击 **UNDOCK**，等待原端口分离至少 20 m。确认任务状态为完成。多船组合可先用 **NEXT DOCKED VESSEL** 选择连接。

## 自己发射两艘船

机库中选择 D01。首船升空前在控制台输入 `cosm.Ascent.DueEast 1`，让两次自动上升均以发射点当地正东为初始航向。值为 0 时恢复原有卫星轨道面策略。这个开关只影响之后启动的上升任务。

首船进入稳定停泊轨道后切换到轨道传播，选择合适的发射窗口再发射第二艘。地图设首船为目标，在第二艘启用 RCS，依次选择 **START D01** 与 **AUTO DOCK**。若只需要交会和停靠等待，选择 **RENDEZVOUS**。自动对接允许从远距离启动，仍要有同一参考天体、匹配的空闲端口、可控的追踪船及无主动飞控的目标。找不到安全轨迹时需调整相位或发射时刻。

## 从两次发射到任务完成

在 [ContinuousD01](../../Source/CosmFoundry/Private/Tests/CosmDockRouteTest.cpp) 中，`LaunchPair` 连续两次从 VAB 载入相同预制船，实际发射、分级和入轨。保留首船身份，第二次起飞后没有人为摆放目标、重置燃料或直接调用锁定。飞控完成对接后，测试才调用实际调拨和释放接口。

- 首次尝试在首船入轨后立即发射第二艘，找不到满足大气层净空的交会路径。
- 第二次按首船轨道平均角速度与主星自转在轨道法向的分量计算相对周期，仍采用默认上升航向。匹配速度需要约 1,092 m/s，进入接近时仅余 537 kg，在抵达端口前耗尽。
- 第三次让两艘船都向东发射。第二次起飞窗口取首船起飞时刻加一个相对周期，再留 6 秒相位差。这是当前 D01 在该起点的测试参数，尚未实现任意纬度、轨道面和构型的自动窗口求解。
- 这轮实测两船入轨后各剩 5,677 和 5,694 kg 燃料。追踪船匹配速度点火约 423.2 m/s，进入相对接近时相距 6.89 km。进入 2 km 后按端口接近，锁定时余 412.42 kg。保持 30 秒，接收 100 kg 后余 512.42 kg，再释放并滑行至端口间距 20.002 m。测试在调拨前后校验两船燃料总量和目标身份。

```powershell
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Flight.VesselApproach.ContinuousD01
.\Scripts\Test\RunTests.ps1 -Game -TestFilter "CosmFoundry.Flight.D01DockCraft+CosmFoundry.Flight.VesselApproach"
```

`NearPair` 与 `OrbitPair` 复用练习入口的场景构建逻辑。原有 [D01 测试](ORBITAL_DOCKING_D01_2026-12-27.md) 另行覆盖锁定中存读档、往返调拨净额、换接和目标丢失。当前使用刚性锁止。实际任务日志见本机 `Saved/TestReports/Docking`。

> **2027-01-02 更新**：上文的 5,677/5,694 kg 与 412.42 kg 是 Forge 上面级的历史批次。部件核对后 D01 上面级已改为 Vesta（376 s），当前实测入轨余量 8,680.45 kg、锁定余量 3,790.82 kg（`GameplayTests-20270102-012516.log`）；`VesselApproach.D01` 与 `ContinuousD01` 3/3 均通过。明细与油量分解见 [D01 燃料余量与部件数值核对](D01_FUEL_AND_PART_AUDIT_2027-01-02.md)。
