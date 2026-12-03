# 阶段 0 游戏行为基线

> 基线为 `v0.2.0`（`9abea45`）。行为验收通过现有游戏入口执行。模块演进方向见 [目标架构图](../Docs/TARGET_ARCHITECTURE.md)。

## 运行

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered.MapVesselMenu
.\Scripts\Test\RunAutoTransferSmoke.cmd
```

无渲染用例在 Win64 的 `-game -nullrhi` 世界中运行，使用固定随机种子和 60 Hz 步长。各用例重新进入 `Entry`，等待游戏模式和飞船就绪后初始化场景。等待以墙钟计时，超时时记录具体步骤。游戏报告写入 `Saved/TestReports/Gameplay/`，日志写入 `Saved/Logs/GameplayTests-latest.log`。

`-RenderedGame` 在支持游戏渲染且系统可识别鼠标的 Win64 主机上以 1280×720 离屏运行。地图用例用视口中的模拟指针命中飞船标记，走现有的点击处理和 Slate 菜单。报告写入 `Saved/TestReports/RenderedGameplay/`，日志写入 `Saved/Logs/RenderedGameplayTests-latest.log`。

## 回归场景

准备阶段使用现有 QA 轨道入口或直接设定初始状态，执行和观察发生在真实游戏世界中。`MapVesselMenu` 使用渲染组，其余用例属于 `CosmFoundry.Baseline`。

| 用例 | 入口与准备 | 验收结果 |
| --- | --- | --- |
| `AssemblyLaunch` | 持有世界初始飞船，进入 VAB，使用默认装配按 `LAUNCH` 滑出到发射台，再用 `W` 加油门。 | 生成并接管一艘新船，原船保留，零件数与 VAB 一致，从第 0 级停在台上。随后可观测到燃料下降和船体相对发射台抬升至少 5 m。 |
| `FiniteNodeBurn` | 在 Foundry-1 的 200 km 停泊轨道创建顺行 20 m/s 节点。夹具初始化到点火窗口附近，然后走 `EXEC`。 | 在节点仍有效时观测到推力和耗油，随后节点完成清理，油门保持切断至少 0.25 宇宙秒。 |
| `CancelNodeBurn` | 同样的点火准备，观测到推力和耗油后执行 `CosmNodeClear`。 | 清理节点，油门切断并持续保持。 |
| `ManualNodeBurn` | 用 `CosmNodeManualBurn` 开始同样的节点引导，等待超过点火时刻后按 `W`。 | 等待期间油门与燃料量保持。玩家给油后有耗油，节点完成时切断油门。 |
| `MapAndVesselSwitch` | 两艘独立飞船。开关地图后通过 `CosmNextVessel` 换船。 | 开图暂停自动重定位，关图恢复原船及重定位。换船使占有和原点焦点都转到目标船，并清除对该船的导航目标。 |
| `SeparateVesselPlans` | 两艘飞船分别建立 20 m/s 和 10 m/s 节点。在第二艘船上清理节点，再切回第一艘。 | 第二艘船的计划清理后，第一艘船保留自己的节点与目标速度增量。 |
| `MapVesselMenu` | 在渲染视口内命中另一艘船的地图标记，触发选船菜单和 `SWITCH CONTROL`。 | 菜单返回飞行视图，接管所选飞船并转移原点焦点，恢复重定位并清除对该船的导航目标。 |
| `LandingAndEva` | 在赤道基地发射台上方，以低高度和低垂直速度释放飞船，等待 PQS 接触。通过 `E` 出舱，再用 `F` 登船。 | 产生 Foundry-1 着陆记录。玩家在同一个太空世界中拥有 EVA 角色，登船后回到原飞船。 |
| `ColonyPlacement` | 给建造管理器传入固定位置，分别提供陡坡与平地的命中法线。建筑定义含 0.5 秒施工、每秒产 2 电力及耗 0.25 水。 | 拒绝陡坡放置，平地放置一个建筑。施工期间无有效产耗，建成后两个速率与定义一致。 |
| `LegacySaveRestore` | 从固定的 schema 1/2 样本分别复制到临时测试槽，使用现有存档子系统加载。 | schema 1 恢复 1234.5 s 的宇宙时刻、单船 rails 状态与 137 kg 燃料。schema 2 重建两艘船，正确接管 83 kg 燃料的三件部件飞船，另一艘保有 41 kg 燃料。 |
| `EphemerisAndRebase` | 在宇宙历元读取原版星系，将焦点船分别移到原点两侧，触发两次 UE 世界原点重定位。 | 校验 7 个天体的父子关系、母星球的历元状态及场景位置。重定位前后同一点的宇宙坐标和离基准半径的高度允许 0.02 m 舍入差。 |
| `LegacyCraft` | 把固定的 schema 1 两级飞船配方复制到临时槽，通过 VAB 载入后再次保存。 | 原样写出零件 ID、挂载关系、分级、对称配置与变换，旋转允许 0.0001° 的序列化误差。 |
| `SoiContinuity` | 将飞船置于 Dustmoon 的 SOI 边缘外 15 m，关油门，在 1× 时间下自然进入月球参考系。 | 以恒星惯性系比较相邻步。位置与线性外推相差小于 0.6 m，绝对速度每步变化小于 0.15 m/s。用例等到飞船实际重锚到月球。 |
| `CrossWorldFlight` | 置飞船于 Foundry-1 的 25 km 基准高度并赋予水平速度，执行 `CosmEntry`。等待地表火箭落地，再用高度夹具触发正常的 100 km 升空交接。 | 两次实际换世界。依照飞船状态的天体和历元比较位置、速度与姿态，核对第 1 级与 121 kg 燃料都在返回太空后保留。 |

世界存档样本位于 [`Fixtures/Stage0`](Fixtures/Stage0)。两份样本都由 `v0.2.0` 的 `UCosmSaveGame` 结构和 UE 序列化器生成。schema 1 样本使用单船兼容字段，schema 2 样本使用多船字段。测试读取固定字节，使用独立槽名并在读回后清理测试槽。格式背景见 [存档与飞船配方](../Docs/SAVE_AND_CRAFT_FORMATS.md)。

## 证据的范围

- 现有自动转移 smoke 仍验证星系初始化和 `DEPARTURE` 入口。有限点火用例单独验证推力与燃料的实际变化。
- 无渲染场景提供确定的输入与状态起点。相机画面、地形缝、渲染帧时间和成品包观感按 [手工验收清单](ManualChecks.md) 复核。
- 后续对照性能时使用相同的引擎版本、硬件、场景、视角与飞船数量。以日志记录阶段起止，并在相同场景比较帧时间和地形加载表现。
