# Aero Lab 风洞与姿态响应

入口在 VAB 顶部的 CM / CP 旁。先放置至少一个连接件，点击 AERO LAB，使用 BACK TO VAB 返回。风洞读取机库当前已连接设计，只修改面板里的试验参数，关闭面板时丢弃当前工况，已固定的曲线保留到退出机库。更换部件后重新打开即可。工业货物、活动乘员、分离碎片和已对接客船均不在机库设计中。

![Aero Lab 实机画面](../Verification/AeroLab.png)

## 三维预览、曲线对比与自由转动

1. 打开 **3D VIEW**，拖动模型调整视角。相机与试验姿态独立。**2D MAP** 切回部件包围盒。三维视图在隔离的预览场景复用 VAB 的网格、材质和分级状态。蓝色流线按来流方向与部件投影轮廓几何偏转，移动标记只表示方向。没有求解流体速度、压力场或尾流，流线不参与计算。
2. 点击 **RELEASE 5s**。初始角速度为零，沿用当前攻角、侧滑、滚转、燃料、级段和限幅选择。每次以 120 Hz 积分 5 秒，固定质心处的来流和环境。力矩每步重算，包括部件随旋转产生的相对空速。完整湿质量惯量张量包含部件朝向与平行轴项。使用刚体欧拉方程及四元数中点积分，没有 SAS、推力、平动、燃料消耗或热损伤。单步转角超过 0.15 rad 或数值失效会提前停止并显示 STEP LIMIT。
3. 点击下方时间轴，选择最近采样。金线标记所选时间，三维视角、受力箭头、逐件列表和系数按该时刻重算。二维图保持箭体坐标系。左栏始终表示初始条件。攻角曲线展开跨越 ±180° 的连续转动，速率为机体角速度模长。**SWEEPS** 返回静态扫描，改动输入会清除本次响应。
4. 用 **PIN RUN** 固定当前曲线。如果需要比较动态响应，请先完成释放再固定。更换构型、分级或回到 VAB 修改部件后再打开风洞，玫红色曲线为基线。用相同工况、参考直径和限幅模式比较。图表纵轴按两组数据统一缩放。**UNPIN** 取消固定。
5. **EXPORT CSV** 导出当前试件的初始静态数据、扫描，以及已完成的响应时间序列。基线需要单独导出。每次响应与三维视图最多支持 512 个已连接且未分离的部件，更大的设计仍可使用二维静态扫描。

![三维风洞及自由转动](../Verification/AeroLab3D.png)

### CFD 参考视图（`CFD VIEW`）

- 顶栏 `CFD VIEW` 进入离线 SU2 参考视图（`EXIT CFD` 返回风洞）；此视图**不是当前试件的气动求解**，只读 `Saved/AeroLab/Cfd/*.cfd.json`，目录为空时回退到仓库 `Tools/AeroReferenceData/cfd/`。
- 当前数据由 `Tools/AeroCfd/export_cfd_view.py` 从真实 SU2 v8.6.0 RANS SST 离线计算输出生成：`cylinder_m03`（M0.30，3000 步非定常尾流快照，CD 0.365）与 `cylinder_m2`（M2.00，AUSM/CFL2 8000 步，CD≈1.472），均为 16384 四边形 O 网格、远场 15D、128 个表面采样、73×65 场网格。来源、容差与限制见 [AERO_CFD_VIEW_2026-12-29.md](../Verification/AERO_CFD_VIEW_2026-12-29.md)。
- 默认按左侧 `Mach` 选最接近的 CFD 算例（M0.8 → M0.3，改到 M2.0 → M2.0）；右侧 `03 CFD DATASETS` 显示全部算例，点击行固定（`PINNED`），`RESET` 或重新进入 `CFD VIEW` 取消固定并恢复按 Mach 自动匹配。左侧试件的几何、质量、攻角等不参与 CFD 数据计算，改动 Mach 只切换最近算例。
- 中间面板：Mach 场热图 + 等值线（M2 可见弓形激波与尾流；M0.3 为涡脱落尾流）、按表面 Cp 着色的圆柱环、Mach/Cp 色标与算例元数据；底部三张曲线图显示 `SURFACE Cp / THETA deg`、`MACH / X/D (CUT Y/D 0.75)`、`CD / ITERATION`。`EXPORT CSV` 仍只导出当前试件风洞数据，不导出 CFD 参考数据集。
- 验收：编辑器自动化 `CosmFoundry.AeroLab.CfdReference` 检查数据解析、字段范围与最近 Mach 选择；离屏渲染 `CosmFoundry.Rendered.AeroLab` 点击 `LabCfd` 并保存 `Saved/Screenshots/AeroLabCfd.png`。

![Aero Lab CFD 参考视图](../Verification/AeroLabCfd.png)

## 操作

- 天体按钮轮换当前星系中有表面的天体。Altitude 使用天体基准面以上的千米数。选择无大气天体或超过大气顶时，气动力归零，系数和曲线停用。
- 输入框可拖动或键入。点击 Mach 切换到 m/s，切换天体或高度时保持当前模式下的设定量。速度是相对共转大气的空速。
- AoA 是有符号攻角，Slip 是侧滑角，Roll 绕箭体 +Z 旋转试验平面，单位均为度。Fuel 统一调整所有保留贮箱的填充百分比。STAGE 依次移除较早级并重算遮挡，回到第一级可恢复整船。
- FLIGHT 按飞行的 12 g 合力上限同比缩放力与力矩。RAW 显示无限幅载荷。识别跨声速峰值或失速时优先使用 RAW。12 g LIMIT 只说明当前工况发生限幅。
- 载荷图将各部件物理包围盒投影到俯仰平面。机头向右，蓝箭头是投影来流，绿色箭头表示当前页部件的投影力，长度采用相对峰值的平方根缩放。点击表格行单独查看，再点取消。Open 是来流方向的几何暴露比例，不能直接作为受力比例。表格按合力大小排序，力和力矩分别用 kN、kNm。
- 点击曲线横坐标切换工况。Cd 扫描 Mach 0.05 至 6，跨音速区步长 0.05。Cl 和 Cm 在当前 Mach 下扫描攻角 −30° 至 +30°。金色竖线标记当前值，扫描范围外不显示。EXPORT CSV 写入 Saved/AeroLab，包含工况、总载荷、所有部件的力和作用点、绕质心的力矩以及扫描结果，采用 N、m、N·m。

## 游戏外独立监测程序（Aero Monitor）

类似 [FlightMonitor](../Performance/FLIGHT_MONITOR.md) 的游戏外监测系统。独立程序窗口 `Saved/Tools/CosmAeroMonitor.exe` 由 `Tools/AeroMonitor/Start.cmd` 构建并启动（或 `Scripts/Test/RunAeroMonitor.cmd`，`--build` 只编译）。程序不启动 Unreal、不依赖游戏进程存活，也不与游戏通信；只读实时跟随 `UCosmFlightAeroRecorder` 写出的 `Saved/AeroLab/Flight/flight-aero-*.csv`（默认目录为 EXE 旁的 `../AeroLab/Flight`），因此可以与游戏并排、放在副屏或事后离线回放。

- **顶栏**：状态胶囊（`LIVE` 实时跟随最新会话且文件 3 s 内有写入；`IDLE` 最新会话暂无新写入；`PAUSED` 画面冻结但后台继续读取；`HISTORY` 历史回放/固定文件；`WAITING` 尚无记录）、会话下拉（切换任意历史 CSV 或跟随最新）、`冻结/继续`、`最新`、`打开回放`、`置顶`。
- **指标卡**：MACH（含空速）、动压 q（含密度）、攻角 AoA（含侧滑）、气动载荷（含阻力/升力）、阻力系数 Cd（含 Cl/Cm）、质量（含燃料与油门）。
- **图表（TELEMETRY 视图）**：Mach 随时间（含 M 1.0 参考线）、动压 q 随时间（标出窗口内 MAX Q）、AoA 与侧滑随时间、极线（`Cd–Mach` / `Cl–AoA` / `Cm–AoA` 页签）。时间窗口默认 120 s，滚轮在 15 s–2400 s 间缩放；新会话从左侧开始延伸，超过窗口后滚动。
- **气流演示（FLOW 视图，默认）**：左半 `FLOW 2D` 侧视 —— 按记录器几何投影的火箭轮廓、绕流流线（蓝→青、移动亮划与方向箭头）、超声速激波线（Mach 角）、大攻角尾流摆动、推力尾焰，以及质心/压心与 `V`/阻力/升力/推力矢量、AoA 圆弧和顶部读数；右半 `FLOW 3D` —— 真实部件几何的 3D 火箭（盒体/棱柱，按深度排序与光照着色）、前后分层 3D 流线、激波锥、CP/COM 标记与坐标三轴；可拖动旋转、双击/`RESET` 复位、`AUTO` 自动旋转。两图均为几何气流示意（非 CFD），由 `aoa_deg`/`slip_deg`/Mach 与几何旁文件驱动。
- **右栏**：飞行器/天体/级段/高度/大气（ρ、p、T、a）/推进；4 个气动力、力矩三分量、Cd/Cl/Cm、参考面积/直径、CP 局部坐标及状态标签（`NOMINAL` / `VACUUM` / `12 G LIMITER`）；会话文件名、行数、跳过行数、时长、采样率，以及 MAX MACH、MAX Q（含高度）、MAX LOAD、PEAK ALT、限幅行数与最近写入时间。
- **时间轴**：底部整段会话时间轴，可拖动或点击定位（自动进入 `PAUSED`），双击或 `最新` 返回实时；轴上标出 12 g 限幅样本、MAX Q 与 MAX MACH。键盘：空格冻结/继续，`End` 回到最新，左右方向键逐样本移动（单步 0.1 s）。
- 不修改游戏内任何状态，只读取 CSV。导出快照与自动化参数见 [Aero Monitor 使用说明](AERO_MONITOR.md)。

![游戏外 Aero Monitor 实时监测（再入段）](../Verification/AeroMonitorFlowLive.png)

同一时刻游戏内 `AERO INFO / FLIGHT` 与外部 Aero Monitor 的数据对照（再入 T+72 s，q ≈ 9.0 kPa，Mach ≈ 0.59）：

![游戏内 Aero Info 与外部监测同屏](../Verification/AeroInfoLive.png)

## 独立风洞窗口（`-CosmAeroLab`）

`Scripts/Test/RunAeroLab.cmd` 或 `.\Scripts\Test\RunGame.ps1 -Scenario aerolab` 以开发程序窗口打开风洞界面本身（`-CosmAeroLab`，仅开发版；Shipping 不提供入口），便于不进入 VAB 直接做构型试验。它不是上面的飞行监测程序。天体列表直接读取 `Config/CosmSystem.json` 中有表面的天体（`SampleAir` 与飞行一致，含 `atmosphereTemperature` 覆盖；默认 Foundry-1），试件为目录装配的 Foundry Launch Vehicle（含指令舱上的天线、电池、温度计、太阳翼）。标题栏按钮为 STOCK CRAFT / TEST ADAPTERS，右上 EXIT 退出；其余操作与 VAB 内风洞一致。

![独立 Aero Lab 风洞窗口](../Verification/AeroLabStandalone.png)

## 游戏内独立信息窗口（AERO INFO / FLIGHT）

任意游戏视图中按 `O` 键（或控制台执行 `CosmAeroInfo`）打开/关闭右上角浮动的飞行气动信息窗。窗口显示当前受控飞船最近一次飞行气动解算：天体/级/高度、速度/Mach/动压、密度/温度/声速、AoA/侧滑/12 g 限幅标记、阻力/升力/载荷、Cd/Cl/Cm、质量/燃料/推力，以及 240 点滚动曲线（Mach、q、AoA）。顶部显示实时记录状态（REC ON/OFF、当前文件名与行数），`REC ON/OFF` 按钮切换 `cosm.AeroRecord`，`CLOSE` 或再按 `O` 关闭。没有受控飞船时显示占位提示；在轨道/无大气时气动量为零。与外部 Aero Monitor 读取同一份记录，数值一致（见上方同屏对照）。

![游戏内飞行气动信息窗](../Verification/AeroInfo.png)

## 飞行气动实时记录

- `cosm.AeroRecord`（默认 1，0 关闭）控制是否记录；`cosm.AeroRecordHz`（默认 10，钳制 1–120）为按模拟时间的采样率。
- 仅记录玩家受控飞船（`GetVizVessel`）且未在轨道上的时刻；写入 `Saved/AeroLab/Flight/flight-aero-<时间戳>.csv`，每 0.5 s 或 8 KB 刷新，飞行中即可读取。每次游戏进程开始记录时新建一个会话文件。
- 主 CSV 共 **88 列**。原有 85 列位置保持不变，末尾增加 `raw_force_n`、`raw_torque_nm`、`applied_scale`，详见[载荷分流](AERO_CONSISTENCY_PLAN.md)。旧版 35 列和 85 列 CSV 仍可回放。
  - 0–34（原样保留）：`universe_s,body,vessel,vessel_guid,stage,alt_m,air_density_kg_m3,air_pressure_pa,air_temperature_k,sound_speed_mps,speed_mps,mach,q_pa,aoa_deg,slip_deg,mass_kg,fuel_kg,throttle,thrust_n,drag_n,lift_n,induced_drag_n,load_n,torque_x_nm,torque_y_nm,torque_z_nm,cp_x_m,cp_y_m,cp_z_m,cd,cl,cm,ref_area_m2,ref_diameter_m,limited`。
  - 35–49 姿态与真实力矢量（箭体系）：`omega_x_rad_s,omega_y_rad_s,omega_z_rad_s,drag_dir_x,drag_dir_y,drag_dir_z,lift_dir_x,lift_dir_y,lift_dir_z,drag_fx_n,drag_fy_n,drag_fz_n,lift_fx_n,lift_fy_n,lift_fz_n`；来源 `AVessel::GetAngularVelocityLocalRad()` 与 `LastAero.DragDirLocal/LiftDirLocal/DragForceLocalN/LiftForceLocalN`。
  - 50–60 轨道与质量：`vertical_mps,apo_m,peri_m,ecc,inc_deg,orbit_bound,stage_fuel_kg,stage_fuel_cap_kg,stage_fuels_kg,mass_nonfuel_kg,payload_mass_kg`；`GetOrbitElements` 仅在相对当前参考天体为束缚椭圆时置 `orbit_bound=1`，否则 `apo_m/peri_m/ecc=-1`、`inc_deg=0`；`stage_fuels_kg` 为 `|` 分隔的各 StageFuelKg。
  - 61–72 热摘要：`hottest_shield_k,peak_flux_wm2,total_loss_kg,ablator_fraction,shield_coverage,critical_k,critical_limit_k,critical_part_id,critical_shield_prot,chute_too_hot,heat_flux_wm2,heat_temp_k`（`GetThermal()` 与飞船热表 `HeatFluxWm2/HeatTempK`）。
  - 73–75 结构：`min_joint_strength_n,joint_utilization,damaged_joint_count`（`LastAero.MinJointStrengthN`、`GetLastJointUtilization()`、`GetDamagedJointCount()`）。
  - 76–84 逐件层（与活动 `AeroParts` 同序、与 `.parts.csv` 当前级段块同序）：`part_ids,part_temps_k,part_ablated_kg,part_limits_k,part_core_k,part_mass_kg,part_fuel_kg,part_forces_n,part_points_m`。前 7 列用 `|` 分隔；`part_forces_n`/`part_points_m` 每个部件为 `fx:fy:fz` / `x:y:z` 三元组。温度和烧蚀来自 `GetThermal().Parts()`（`PartId/TemperatureK/AblatedKg`）；`part_limits_k` 取部件 `MaxTemperatureK`，`part_core_k` 为 `CoreTemperatureK`（-1 表示无热芯）；质量/燃料来自 `GetPartMassStates()`；力/作用点是 `ApplyAeroLoads` 中 `SolveParts(..., OutForcesN, OutPointsM)` 的缓存（真空/休眠时为零或部件位置）。`AVessel::GetLastAeroForcesLocalN()/GetLastAeroPointsLocalM()` 公开只读访问。
- 几何旁文件 `flight-aero-<时间戳>.parts.csv`（同会话、按 `vessel_stage` 分块追加，首次记录与飞行中切换级段时写入）：`vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags`；供外部 Aero Monitor 的 2D/3D 气流图显示实际部件几何与质心（坐标同 CP 的箭体根坐标系；`flags`：1 圆形、2 锥、4 隔热盾、8 翼面、16 降落伞）。旧 CSV 没有旁文件时监测程序回退到内置示意火箭。
- `aoa_deg` 为速度与箭体 +Z 的总夹角；`slip_deg = asin(V_y/|V|)`（机体系 +Y 向右）；`limited` 表示当步触发 12 g 限幅。`Cd = DragN/(q·S)`、`Cl = LiftN/(q·S)`、`Cm = TorqueLocalNm.Y/(q·S·D)`（绕质心机体系 Y 轴），参考面积/直径与风洞一致（最大非翼部件直径圆面积，纯翼面取翼面积）。`FCosmAeroResult` 含 `SoundSpeedMps`、`SlipDeg`、`bLimited` 及 `DragDirLocal/LiftDirLocal/DragForceLocalN/LiftForceLocalN`。
- 实现：`Source/CosmFoundry/Private/CosmFlightAeroRecorder.h/.cpp`（WorldSubsystem，CSV + 几何旁文件）、`CosmAeroInfoWindow.h/.cpp`、`CosmAeroLabWindow.h/.cpp`；外部监测程序 `Tools/AeroMonitor/`（`AeroMonitor.cs`、`AeroDashboard.cs`、`AeroFlow.cs`、`Start.cmd`、`Test.ps1`），热/结构/姿态/逐件/联动遥测的显示与验证见 [Aero Monitor 设计](AERO_MONITOR.md)。

## 物理约定和限制

复用 FCosmBodyInfo::SampleAir、CosmVesselAero::BuildParts 和 SolveParts。飞行积分器、部件目录和存档格式不变。每次打开使用一份已连接设计，切级时重建几何，改变工况时重新采样。静态扫描固定姿态，无推力、角速度、降落伞展开、烧蚀及结构断裂。静态恢复力矩不能单独证明动态稳定性。2026-12-29 起 `BuildParts/SolveParts` 使用并集遮挡与尾流/底压闭合缓存、翼面 4×2 条带、修正牛顿高 Mach 横流与分离阻力标定（详见 [CFD 拟真路线图](AERO_CFD_ROADMAP.md)）；`cosm.Aero.Model 0` 可切换到旧路径做 A/B 对比。

零滚转时，正攻角将速度从 +Z 偏向 −X，正升力沿垂直于空速的 +X 侧，正俯仰绕 +Y。Lift 是合升力大小，Cl 取其有符号投影。参考面积 S 为最大非翼部件横向直径 D 对应的圆面积，纯翼面取总翼面积并反算等效 D；含 `Aircraft` 整体机时 S 取各机 `WingAreaM2` 之和、D 取面积加权 MAC（`f35a` 为 42.7 m² / 4.17 m，故 Cm 按 `q·S·MAC`，Pitch margin 以 MAC 计）。Cd、Cl 按 qS 归一化，Cm 按 qSD 归一化。跨级比较时注意参考面积变化。

金色十字是当前燃料下的质心，蓝色菱形 CP 是逐件受力模长加权的作用中心。Pitch margin 用当前 Mach、滚转平面和燃料量，在零侧滑下取 ±2° 未限幅扰动的力矩差与法向力差计算，正值表示该平面的小扰动恢复趋势。VAB 顶部的稳定评级则使用满油、Mach 0.30 和两轴较小裕度。详见[气动设计](VESSEL_AERO.md)。

## 验收建议

1. 以对称尾翼火箭为例，选 RAW，分别记录 ±6° 的 Cl 和 Cm。对称试件应表现为升力反号、阻力接近。把尾翼移向头部后重新进入，对比裕度。
2. 切级、改变燃料、翻页并点选零件，导出 CSV。逐件力矩应等于作用点相对质心的位置叉乘受力，求和应与整船一致。
3. 选择无大气天体，再返回原天体，检查载荷清零及恢复。退出后检查原设计、相机、分级和调试消息状态。

## 变径连接器试件

点击 TEST ADAPTERS 切换到试件，再点 VAB DESIGN 回到机库设计，切换时保留来流并重置级段。试件使用四段燃料箱、三款[变径件](../../Art/CF25R/ADAPTERS.md)和一个小整流锥，按下端 3.75 m 至上端 0.625 m 排列。它只用于静态风洞比较，不写入机库历史，也不具备发射所需的控制与动力系统。

![变径连接器实机风洞](../Verification/AeroLabAdapters.png)

[实测导出样例](../Verification/AeroLabAdapters.csv)采用 Foundry-1 基准高度 5 km、Mach 0.8、攻角 6°、满油、整船、启用飞行限幅。此时未触发限幅。结果为动压 21.373 kPa、阻力 91.465 kN、总升力 33.000 kN、俯仰力矩 +209.523 kNm。小扰动俯仰裕度 −1.54 D，说明该无尾翼试件在当前平面有发散趋势。Cd 扫描峰值约 0.479，位于 Mach 1.05。导出的逐件力和作用点独立重算合力与力矩，通过 0.01 N 和 0.01 Nm 误差检查。

## 复验入口

- 编辑器运行 CosmFoundry.AeroLab（含 `CfdReference` 离线 CFD 数据解析/最近 Mach 测试），检查逐件合力与力矩、正负攻角、参考面积、限幅、真空、千片圆盘积分、端口匹配、遮挡和分级；`CosmFoundry.AeroLab.StandaloneWindow` 检查独立窗口的天体加载、库装试件与评估；`CosmFoundry.AeroLab.FlightRecorder` 检查飞行 CSV 列与求解器侧滑/限幅字段。
- 游戏模式运行 CosmFoundry.Flight.RigidBody.AdapterCompound，检查三款真实 Chaos 凸包、焊接后模拟质量及刷新后质量。其余刚体回归覆盖发射台分级、旋转地表着陆、RCS 与触地材质。
- 离屏渲染运行 CosmFoundry.Rendered.AeroLab、CosmFoundry.Rendered.VabEditor 和 CosmFoundry.Rendered.AeroInfo。检查试件切换、导出、返回、空设计保护、VAB 操作与游戏内 Aero Info 窗口开关/截图；测试截图写入 Saved/Screenshots。
- 外部监测程序运行 `powershell -File Tools\AeroMonitor\Test.ps1`：编译 `CosmAeroMonitor.exe` 后验证实时跟随新会话轮换、增量尾读（含半行与坏行恢复）、`--file` 回放（含带逗号/引号的船名）、`.parts.csv` 多级段几何解析、FLOW/TELEMETRY/PARTS/CFD 视图切换、`--cursor maxq`/秒定位、离线 CFD 参考快照/最近 Mach/算例固定和快照导出。
- 已知边界包括固定来流近似、侧向遮挡的包围盒近似、同一级所有油箱统一填充、未对万件构型连续拖动风洞控件做性能验收。开启风洞期间暂时关闭 UE 全局屏幕调试消息显示，退出时还原原设置。

## 第二阶段实测记录

UE 5.8 Win64 Development 编译成功。编辑器 263 项通过，Rendered.AeroLab、Rendered.VabEditor 两项通过，Baseline.LegacyCraft 与两项 Baseline.Vab 共三项通过。用双部件对称试件比较 120 Hz 与 240 Hz 在 0.1 s 的攻角，差值低于 0.25°，未对全部构型验证步长收敛。

[变径试件释放数据](../Verification/AeroLabRelease.csv)共 601 个时刻，起始条件与上方变径试件一致。2.8 s 时攻角 53.88°、角速度 53.63°/s，5 s 时展开角 245.13°。说明固定来流下姿态发散，不能直接推算实飞翻转时间。渲染测试固定 Foundry Launch Vehicle 基线，切到变径试件后再次释放，通过时间图选择 2.8 s，检查导出、切回、关闭及重新打开风洞。实际测试未覆盖打包版本或所有显卡。
