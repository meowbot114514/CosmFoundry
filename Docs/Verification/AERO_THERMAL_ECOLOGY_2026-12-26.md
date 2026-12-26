# 气动、热力与程序化生态联合验收

2026-12-26 · Windows · Unreal Engine 5.8 · CosmFoundryEditor Development

## 结果

按自动化测试完整名称去重，358 项通过。另有 Planet Lab 独立预览和自动转移冒烟测试。以下记录按阶段保留，包含不同增量构建及同名复跑，不能将各行直接相加。日志名省略日期前缀 `20261226-`，本机可查[逐项结果](../../Saved/AeroReview/Acceptance.csv)。

| 检查 | 结果 | 日志类型、时间 |
| --- | --- | --- |
| 编译编辑器 | 成功 | Build-CosmFoundryEditor-Development 215518 |
| 编辑器全量 | 246 / 246 | Tests 215544 |
| 行为基线及专项 | 40 / 40，其中 29 项为 Baseline | GameplayTests 214450，副本 |
| 飞行全量 | 68 / 68，其中 12 项为着陆 | GameplayTests 215001，副本 |
| 模组飞行硬件和本地发射 | 2 / 2 | GameplayTests 214923，副本 |
| 跨进程存档、恢复 | 2 / 2 | GameplayTests 215348、215403 |
| 烧穿顺序修正后热损伤、分离及再入 | 8 / 8 | GameplayTests 215415 |
| 地块边缘修正后近地飞行、碰撞及再入 | 9 / 9 | GameplayTests 215850 |
| 离屏渲染含 Swarm | 12 / 12 | RenderedGameplayTests 215617 |
| 近景材质最后调整后的 SurfaceAudit | 1 / 1 | RenderedGameplayTests 220131 |
| 星球实验室预览 | 完成 7 个视点 | Launch-planetlab 213811 |
| 自动转移 | 通过 | AutoTransferSmoke 215441 |

飞行全量回归使用 214601 编译的副本。后续修改了烧穿时的遮挡取样顺序、读档测试的时间对齐、近地地块边缘与材质。针对相关路径在主目录复跑，编辑器全量和渲染覆盖地块边缘修复。验收使用开发版，没有打包 Shipping。

本轮还发现两个实际行为问题。碰撞冷却期内从近地刚体切回手动积分会重复广播撞击，已将冷却判断移到事件广播前，复查同次撞击去重及再次撞击。自由逆行返回舱最初失稳，调整了装盾时逆行参考速度和钝头盾受力点，保留了质心不合适的长构型仍可能失稳的测试。

## 范围

| 阶段 | 交付及核验入口 |
| --- | --- |
| P0 | 在当前工作树保留已有改动，先跑三条发射路线、记录整球和局部基准画面。 |
| P1 | [统一大气](../Design/AERO_ENVIRONMENT.md)。天体定义提供分层温压、密度、声速及海面高度，飞船、碎片和制导扣除共转速度。 |
| P2 | [逐件气动](../Design/VESSEL_AERO.md)。旋转截面、遮挡、跨声速阻力、翼面失速、诱导阻力和力矩。手动、Chaos、轨迹预报共用。 |
| P3 | VAB 满油质心、压心和双轴稳定裕度，飞行遥测显示攻角、升阻力与力矩。 |
| P4 | [逐件热力](../Design/VESSEL_HEAT.md)。辐射、对流、连接传热、局部防护、烧蚀以及分级后热状态。 |
| P5 | 默认开启热损伤，验证局部断裂、指令失效、逆行 SAS、伞温与开伞条件、跨进程读档。 |
| P6 | [行星气候与群系](../Design/PLANET_LAB.md)。经度周期水汽输送、迎风降雨、背风干燥、雪线、海冰及不同星球的群系配置。 |
| P7 | 实验室、地块、测绘、球壳和近地地表使用同一气候来源，增加近地程序化材质和固定机位对照。 |
| P8 | 联合回归、玩家入口与离屏检查、性能采样。 |

## 入轨基准

同一工作树先后运行，热损伤在更新后开启。初始记录取自 `GameplayTests-20261226-212504.log`、`213028`，改后首次三项联合运行见 `213856`。数值为个次实测，未对多次飞行取均值。

| 飞行路线 | 改前 | 改后 |
| --- | --- | --- |
| 三级火箭 | 145.3 × 161.8 km，余 9426 kg，峰值 28.1 kPa / 4.00 g | 145.0 × 161.6 km，余 9343 kg，峰值 29.0 kPa / 4.00 g |
| CF25R Pathfinder | 近点 146.3 km，偏心率 0.0056，余 4507 kg，峰值 26.0 kPa | 近点 145.1 km，偏心率 0.0035，余 5597 kg，峰值 33.1 kPa |
| VAB 发射至 Dustmoon | 376.6 秒入轨，近点 145.2 km，余 4109 kg，目标捕获成功 | 374.7 秒入轨，近点 145.2 km，余 4109 kg，目标捕获成功 |

CF25R 的动压峰值升高，余量也有变化。定制飞船应重看稳定裕度和上升曲线。整船质量、阻力与原存档中的装配有关。

## 返回舱

在 VAB 将 Mk1、2.5 m 盾和 Mk16 装在同一返回级。盾热面朝负 Z。沙盒控制台 `CosmReentryTest 0` 保留当前飞船，进入 200 × 35 km 椭圆下降段。代码验证分两部分，`ReentryProbe` 验证命令入口，`ThermalEntry` 直接驱动游戏世界中的固定步积分，分别验证自由逆行姿态和指定偏角。表中偏角从防热盾正对来流开始计算。

| 试验 | 舱温峰值 | 烧蚀量 | 结果 |
| --- | ---: | ---: | --- |
| 自由 SAS，120 Hz | 331.95 K | 10.073 kg | 高热段最大偏差 0.07°，主伞下降 5.6 m/s |
| 正向，120 Hz | 331.95 K | 10.073 kg | 主伞下降 5.6 m/s |
| 正向，30 Hz | 331.95 K | 10.077 kg | 主伞下降 5.6 m/s |
| 偏转 10°，30 Hz | 341.08 K | 8.992 kg | 主伞下降 5.4 m/s |
| 偏转 45°，30 Hz | 500.50 K | 0 kg | 约 68.3 km 热失效 |
| 反向，30 Hz | 491.80 K | 0 kg | 约 74.5 km 热失效 |
| 无盾，30 Hz | 1199.89 K | 0 kg | 约 61.1 km 热失效 |

热失效按首个局部超温部件判定。主伞读数取海面上方约 100 m，实际触地由独立着陆场景覆盖。该试验未连续跟踪同一返回舱进入近地 Chaos 后触地。

## 生态及成本

母星种子 20261125，海洋覆盖率 70.206%，地势 −3212.2 至 8505.2 m，可选发射点 14 个。独立抽样每颗星球 65536 点，母星检测到 14 类陆地和 2 类水域，Ceria 检测到冻海、冰川、雪原和霜岩。11 对山脊样点的迎风和背风平均降雨指数为 0.8346 和 0.3702。母星建气候网格用时 44.3 ms，65536 次联合采样 138.8 ms。降雨指数无量纲，群系表现为地表分类和材质，不包含植物实例或实时天气。

编辑器 `Tests-20261226-215544.log`，4 步预热后 128 步采样。耗时仅覆盖气动力和热节点计算，排除 Chaos、结构求解、渲染等开销。测量时另有一组飞行回归并行，同机不同批次会有波动。

| 件数 | 几何与节点初始化 ms | 每步平均 ms | 每步 P99 ms |
| ---: | ---: | ---: | ---: |
| 20 | 0.030 | 0.0017 | 0.0048 |
| 100 | 0.050 | 0.0134 | 0.0263 |
| 500 | 0.739 | 0.1118 | 0.1318 |
| 10000 | 22.039 | 2.3658 | 2.7057 |

## 地表画面

母星使用固定海岸观察点，地表位于基准球上方 1504.27 m。2 m 近景出现过一条横贯画面的暗边。邻居查询把未知值 255 作为有效细分级别，导致相邻地块之间一直有遮缝裙边。修正邻居查询和重建后，在同一机位确认暗边消失。近地材质以体固坐标生成草簇、碎石、裸土和沙纹，不参与地形高度计算。

最终母星近景 1158 / 1158 个可见区块使用目标材质。49 个局部样点中，可见地面与碰撞面的高度差最大 0.000009 m。1280 × 720 离屏环境采样 90 帧，母星近景 GPU 帧时间中位数 1.878 ms，P95 为 2.265 ms。此值包含画面其他内容，无法单独代表地表着色器开销，也不能推断其他分辨率和显卡的帧率。

[对比页压缩包](../../Saved/AeroReview/SurfaceReview.zip)包含 9 个视点、14 张原始截图和逐项测试结果。解压后打开 `Compare.html` 可拖动分隔线，5 个视点有同机位基准画面。

## 存档和复测

世界格式保持 schema 6，飞船配方保持 schema 1。详见[兼容规则](../SAVE_AND_CRAFT_FORMATS.md)和[环境约定](../adr/0007-air-sampling.md)。跨进程启动后飞船已推进 0.10000 s，Chaos 在本帧施力前采样上一帧姿态。按姿态对应的 0.08333 s 和首末速度计算，应移动 12.797 m，实测残差 0.0207 m。重新加载后在下一步前另验位置、速度、姿态、燃料、逐件温度和烧蚀量。旧档兼容通过缺失字段的测试数据覆盖，没有载入旧版可执行程序实际生成的历史存档。

按[行为基线](../../Tests/Stage0Baseline.md)使用独立临时存档槽。构建及测试日志在本机 `Saved/Logs`。为让飞行回归与增量构建并行，部分无渲染回归使用相同项目与已编译模块的副本，日志在 `Saved/AeroReview/FlightRun/Saved/Logs`。本机[地表对比页](../../Saved/AeroReview/Compare.html)使用运行时截图，清理 Saved 后需重新采集。

```powershell
./Scripts/Build/Build.cmd
./Scripts/Test/RunTests.cmd
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Flight
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Mods.FlightHardware+CosmFoundry.Mods.LocalPartLaunch -ModsDir Tests/Fixtures/Mods
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Persistence.SaveSurfaceFlight -Surface -RoundTripSlot AeroSurfaceFlight1226post
./Scripts/Test/RunTests.cmd -Game -TestFilter CosmFoundry.Persistence.ResumeSurfaceFlight -LoadSlot AeroSurfaceFlight1226post
./Scripts/Test/RunTests.cmd -RenderedGame -TestFilter CosmFoundry.Rendered+CosmFoundry.Baseline.Swarm
./Scripts/Test/RunAutoTransferSmoke.cmd
```
