# F/A-18D Hornet 单件飞行器：凸包、完整气动与全可动部件操控（2026-12-31）

> 输入：用户提供的 `FA18D_V26_Motion.blend`（已原样备份为 `Art/CF25R/fa18d/FA18D_source.blend`）。本次将该模型做成单件目录部件 `fa18d`，完成 21 个镜像对称**凸碰撞包**、38 个分区的**分布式气动模型**（含可动舵面/襟翼/缝翼/减速板/起落架/机翼折叠/LEX 涡升力），并把源文件 111 个动画组全部接入飞行系统的**可动部件实时驱动与键鼠/按键操控**。既有火箭、`f35a` 与旧存档字段语义不变；仅在共享枚举末尾追加类型、在飞机规格末尾追加开关。

![F/A-18D 目录预览](../../Art/CF25R/fa18d/fa18d.png)

> 后续离线几何/CFD 验证：源模型、21 凸包与 38 气动盒的一致性绘图及 31 例 SU2 Euler 分块体校核见 [FA18D_GEOMETRY_AND_SU2_2026-12-31.md](FA18D_GEOMETRY_AND_SU2_2026-12-31.md)（优化前代理盒基线）。
> 随后完成的真实几何气动升级（真实 OBB 几何/后掠外倾局部坐标系、可动翼面联动与真实几何 SU2 复跑）见 [FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md](FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md)。

## 1. 公开参数与来源

| 项目 | 公开数值 | 游戏取值 | 来源/说明 |
|---|---|---|---|
| 机长 / 翼展 / 机高 | 17.07 m / 11.43 m（裸翼；带翼尖导弹 12.31 m）/ 4.66 m | 网格实测 **17.067 / 11.430 / 4.660 m** | NASA TM 107601 Table 3.3/3.4；模型静止包围盒与之一致 |
| 机翼面积 / 平均气动弦 | 400 ft² = **37.16 m²**；MAC 11.523 ft = **3.512 m**；展弦比 3.5 | `WingAreaM2=37.16`，`MACM=3.512` | NASA TM 107601 Table 3.4（参考面积、MAC） |
| 空重 / 内油 / 最大起飞重量 | 23,050 lb = **10,455 kg**；10,860 lb = **4,925 kg**；56,000 lb = 25,400 kg | 干重 10,455 kg，内油 4,925 kg，湿重 **15,380 kg**；MTOW 仅记录不限制 | Aero-web / Aerospaceweb F/A-18C/D 数据表；两座 D 型内油各来源在 10,110–10,860 lb 间有出入，此处取 USN/Aerospaceweb 的 10,860 lb |
| 发动机 | 2 × GE F404-GE-402，单台 17,700–17,750 lbf（78.3–79.0 kN）加力 | 合并推力 **157,400 N**（2 × 78.7 kN），`bAirBreathing=true`，无矢量喷口 | NAVAIR F/A-18 A-D 页；`AirBreathingThrustFactor` 沿用 Mach/密度衰减 |
| 耗油率 / 续航 | 公开 F404 加力 TSFC 数据口径不一（未逐点公开） | `IspSec=1500`（单油门合并干/加力）；满加力流量 10.70 kg/s，内油约 **460 s（7.7 min）** | 游戏标定（与 `f35a` 的 1200 s 同一建模约定），非实测 TSFC |
| 最大速度 / 升限 / 过载 | Mach 1.8 / 50,000 ft (15,240 m) / +7.5 g | 由气动极曲线+推力衰减决定；12 g 统一安全限幅保持 | 见 §3.4 包线 |
| 乘员 | 2（飞行员 + WSO） | `CrewCapacity=2` | F/A-18D 双座型 |
| 翼面几何（NASA TM 107601） | 前缘襟翼 48.4 ft²、后缘襟翼 61.9 ft²、副翼 24.4 ft²、LEX 56.0 ft²、平尾 88.1 ft²（总）、垂尾 52.0 ft²/片、方向舵 7.72 ft²/片、减速板 13.9 ft²；平尾力臂 16.81 ft，垂尾力臂 10.175 ft；尾容量 V_HT=0.321、V_VT=0.0707；垂尾外倾 20° | 分区面积：升力面 37.16 = 固定翼 24.64 + 襟翼 5.75 + 副翼 2.27 + 缝翼 4.50；平尾 8.18；固定垂尾 8.228 + 方向舵 1.434 = 9.662；LEX 5.202；减速板 1.291 m² | GlobalSecurity F/A-18C/D 规格（2.27/4.50/5.75/9.68/1.45/8.18 m²）与 NASA 表一致；分区中心由模型实测轮廓和枢轴确定 |
| 起落架 | 前三点；轮距 3.11 m（公开值），轴距 5.42 m（公开值；模型 6.05 m） | 四点轮地接触：前轮对 (−2.324, ±0.174, +2.983) m、主轮对 (−2.324, ±1.555, −3.067) m | 模型轮胎最低点；轮距 3.11 m；轮半径 0.367 m；停机俯仰 0°（静止网格已三点找平） |

资料链接：

- NAVAIR, *F/A-18 A-D Hornet*：`https://www.navair.navy.mil/product/FA-18-D-Hornet`（2 × F404-GE-402、17,700 lbf/台、MTOW 51,900 lb 等）
- C. S. Buttrill, P. D. Arbuckle, *Simulation Model of a Twin-Tail, High Performance Airplane*, NASA TM 107601, 1992（Table 3.3/3.4：参考面积、MAC、翼面/尾翼面积、尾臂、尾容量、外倾角、偏转限制）
- *NATOPS Flight Manual, Navy Model F/A-18A/B/C/D Aircraft*（A1-F18AC-NFM-000）：襟翼开关 AUTO/HALF/FULL 调度、LEF/TEF/副翼/平尾/方向舵限制、起落架舱门/机翼折叠/着舰钩/减速板/座舱盖/登机梯说明
- GlobalSecurity, *F/A-18 Hornet Specifications*：`https://www.globalsecurity.org/military/systems/aircraft/f-18-specs.htm`（部件面积、轮距/轴距）
- Aerospaceweb / Aero-web F/A-18C/D 规格页：空重、内油、翼展、机高

## 2. 源模型诊断与资产管线

| 项目 | 原始 `FA18D_V26_Motion.blend` |
|---|---|
| 场景/对象 | 255 个网格对象 + 2 个 Empty；无骨架，父子层级 + 直接变换动画 |
| 三角面/顶点 | 1,969,174 三角面 / 1,031,840 顶点；71 种 `M_D_*` 材质 |
| 动作 | 192 帧演示时间线（PARKED → FOLDED → APPROACH → RETRACT → CLEAN → PARKED），112 个 Action、111 个带 `channel` 的动画对象（`D_*` 用于每对象变换，`Display_Deck_clearance` 用于根） |
| 自定义通道 | 每个动画对象带 `channel`、`axis`、`preview`（如 `aileron` ±21、`fold` ±93、`gear` −106.9、`nozzle` 5.7、`slat` 19、`flap` −39、`brake` 54、`canopy` −31、`hook` −31、`ladderYaw` −89、`ladderDrop` −70、`steer` 24、`tire` 360、`rotor` 360 等） |
| 非动画静态子级 | 13 类（折叠翼硬件、副翼/襟翼硬件、脚蹬/扭力销、舱门内部、诱导轮、机翼标记等）并入最近的可动祖先枢轴，不单独驱动 |
| 材质 | 按名称语义 + 最近色映射到 8 个共享 `MB.*`：AlLithium2195、AlAnodized7075、Gunmetal、Titanium6Al4V、Carbon、HeatTintedInconel、SapphireGlass、SafetyRed |

### 2.1 产物与脚本

| 产物 | 说明 |
|---|---|
| `Art/CF25R/fa18d/FA18D_source.blend` | 用户原件备份（未改，117.6 MB） |
| `Art/CF25R/fa18d/fa18d_asset.blend` / `fa18d.glb` / `SM_fa18d.fbx` / `fa18d.png` / `mechanisms.json` | 目录静态网格：**35,765 三角面**、8 材质槽、包围盒居中、FXB 单位立方归一；VAB/目录/预览使用 |
| `Art/CF25R/fa18d/parts/SM_fa18d_body.fbx` | 飞行用机体网格（真实米制局部坐标，**59,699 三角面**） |
| `Art/CF25R/fa18d/parts/SM_fa18d_p_*.fbx` | 111 个可动组件网格（局部枢轴、真实米制，合计 **59,764 三角面**） |
| `Art/CF25R/fa18d/fa18d_articulation.json` | 111 个组件：父索引、静止局部位置/四元数、通道、旋转轴与增益（度/单位）或平移向量（cm/单位） |
| `Art/CF25R/fa18d/fa18d_collision_hulls.json` + `verification/fa18d_collision_hulls.png` | 21 个凸包、体积、质心、覆盖统计与三视图 |
| `fa18d.png` | 960² Cycles 目录预览 |
| `work/fa18d_detailed.npz/.json` | 凸包拟合用静止姿态网格导出 |
| `Tools/PartStudio/build_fa18d.py` | Blender 5.2 无头构建：分组→材质重映射→逐组 Decimate→顺序一致导出→组装目录整机→渲染→JSON |
| `Tools/PartStudio/export_fa18d_mesh.py` | 导出 255 对象/1.97M 三角面静止网格点云供凸包拟合 |
| `Tools/PartStudio/build_fa18d_hulls.py` | 21 组分区、`scipy.spatial.ConvexHull` + 贪心 ε 覆盖压缩（≤80 顶点、10 mm）、严格 L/R 镜像、生成 `.inl` 与统计图 |
| `Tools/PartStudio/generate_fa18d_airframe_table.py` | 生成 38 分区气动种子表 `CosmFA18DAirframe.inl`（校验升力面积 37.16、阻力面积 0.855、波阻 1.12 m²） |
| `Tools/PartStudio/generate_fa18d_articulation_table.py` | 由 `fa18d_articulation.json` 生成 `CosmFA18DArticulation.inl` |
| `Tools/PartStudio/import_fa18d_parts.py` | UE 5.8 commandlet：导入 112 个米制局部枢轴部件到 `/Game/CF25/fa18d/` 并绑定 `M_MB_*` 材质 |
| `Tools/PartStudio/import_fleet.py`（既有，改 69 件活跃校验） | 导入目录静态网格 `/Game/CF25/SM_fa18d`（8 槽、DOP10Z 凸包碰撞） |
| `Data/PartSystem/part_identity_registry.json` | 追加 `fa18d`：`MB-X0-AER-FA18D-A-A`、active、Command |
| `Tools/PartStudio/fleet_inventory.py`、`validate_fleet.py`、`build_fleet.py`、`audit_model_consistency.py` | 目录清单、校验（`fa18d_asset.blend` 特例、`generator=aircraft`）、审计排除 |

坐标转换：源美术坐标 `(X=右翼展, Y=机尾, Z=上)` → 部件坐标 `(X=上, Y=右翼展, Z=机鼻)`：`(p_x,p_y,p_z)=(z−2.3300, x−0.0, −(y+0.0017))`。FBX/GLB 导出前对网格做 `(p_x,−p_y,p_z)` 映射，使 UE 导入后正好落在数值部件坐标；静止枢轴与层级在 Python 中逐组件复核，最大误差 6.4 µm。

Decimate 预算：目录整机由已抽稀的 112 组（约 120k 面）再抽稀到 35,765 面；机体 59,699 面；111 个可动组件按源面数比例分配剩余约 60k 面（每件至少 40–90 面）。

## 3. 物理凸包模型（21 包，严格镜像）

`fa18d_collision_hulls.json` / `CosmFA18DCollisionHulls.inl`：

- 分组：`FuselageNose / FuselageCockpit / FuselageCenter / FuselageAft / IntakeL/R / LEXL/R / WingInnerL/R / WingOuterL/R / StabilatorL/R / VerticalTailL/R / NozzleL/R / GearNose / GearL/R`。
- 左右成对部件用“右半云 ∪ 左半云镜像”求一个规范凸包，左件直接镜像（逐顶点对称误差 **0.0 m**）；机身四段、前起落架和尾喷口用自身镜像闭合。
- 总量：**21 包、1,174 顶点、88.44 m³**（单盒 909.0 m³ 的 9.7%）；源网格全部 1,031,840 个顶点中 **99.773%** 落在 10 mm 凸包容差内，最大外露 20.1 mm（p99 未列，主要来自座舱/喷口曲面）。
- 支撑极值：`+Z` 机鼻 8.5333 m、`−X` 机腹 2.330 m、`+Y` 翼展 5.715 m；与网格包围盒一致，停机时机腹/起落架定位无悬空。
- 运行时接入复用 `FCosmPartPhysicsSpec::HullShapes`：Chaos 复合体逐包建凸形并按体积分配质量份额；解析接触缓存、`HullSupportM`、最低点/离地间隙、发射台与机库支撑均读取这 21 个凸包。`SizeM` 仍为 4.660 × 11.430 × 17.067 m，用于目录归一化、VAB 放置与存档兼容。

## 4. 分布式气动系统

### 4.1 数据（`FCosmPartAircraftSpec`，38 分区）

- 基准：`WingAreaM2=37.16`、`MACM=3.512`、`Span=11.43`、`AR=3.515`、重心 `(-0.35, 0, -1.83) m`（约 26% MAC，位于 25% MAC 气动中心后 1% MAC）、干重 10,455 kg、湿重 15,380 kg；干惯量 `(211500, 127800, 28500)` kg·m²，按质量比放大到湿惯量约 `(311k, 188k, 42k)`（回转半径 4.5 / 3.5 / 1.65 m）。
- 分区：4 机身 + 2 喷口 + 2 进气道 + 2 LEX + 2 内翼固定面 + 2 外翼固定面 + 2 襟翼 + 2 副翼 + 4 前缘缝翼 + 2 平尾 + 2 垂尾 + 2 方向舵 + 7 挂架 + 1 减速板 + 1 起落架阻力项 + 1 着舰钩阻力项 = 38。
- 零升阻力面积 0.855 m²（按 `Cd0_total=(0.855+0.010×8.18)/37.16=0.02521` 含平尾型阻）；波阻面积 1.120 m² 分摊到各分区（M1.05 峰 +0.030 CD）；平尾/垂尾/方向舵各自的波阻与型阻在分量载荷中显式出现。
- 气动中心：升力面面积加权中心 `Z=-1.794 m`（`WingACOffsetM=0.036`），平尾中心 `Z=-6.78`（力臂 4.95 m），垂尾/方向舵中心约 `Z=-5.0~-5.4`。

### 4.2 求解（`CosmVesselAero.cpp::AircraftComponentForce`）

`FCosmAeroFlow::Airframe` 携带 15 个表面/部署量，分区按当地流速 `V = D·V + Ω×r` 独立求解并绕重心累加力与力矩，同时输出每个分区的 `AircraftLoads`：

| 分区/机构 | 模型 |
|---|---|
| 翼面/襟翼/副翼/缝翼 | 局部迎角 + Mach 升力线（`AircraftLiftMachFactor`：M1.0→1.15、M1.6→0.72、M2.0→0.52）+ 失速后 7° 平板过渡；襟翼/副翼/缝翼的 `ΔCL=ControlEffectiveness·δ`；襟翼 30°/缝翼 19° 时全局 `CLmax` 增益最高 +0.45；缝翼/襟翼/副翼偏转附加型阻；后缘襟翼/缝翼低速下增升；诱导阻力 `max(1/(πAR·0.85), 0.25√(M²−1))` |
| LEX | Polhamus 风格涡升力 `CN=Kv·sin²α·cosα`（Kv=8，面积 2.601 m²/侧），诱导阻力 `Kv·|sinα|³`，M<60° 有效 |
| 平尾（全动） | 局部迎角 + 下洗 `0.32α` + 对称/差动偏转（直接作为局部弦线平移），`CL=0.95·tanh(2.6·f(M)·(α_t−ε+δ)/0.95)`；升力垂直当地弦线；型阻/诱导/波阻/偏转阻力 |
| 垂尾/方向舵 | 侧滑角 + 方向舵 `CLδ`，方向舵 `ControlEffectiveness=1.6/rad`；后掠/外倾只进入几何中心，侧力作用于 Y 轴并绕 X 轴产生偏航力矩 |
| 机身/进气道/喷口/挂架 | 侧面积横流 `sinβ|sinβ|` 侧力 + 立方侧阻 + 部件零升/波阻；前飞时按当地流速平方缩放 |
| 减速板 | 54° 平板：`Cd_panel=0.08 sinδ+1.15 sin²δ`（1.291 m²，54° 时 +0.82 m² 阻力面积）与上表面法向力；安装位置在重心后上方，阻力对上仰力矩有贡献（试飞日志：54° 时俯仰力矩 −54.7→−41.8 kN·m，由平尾配平） |
| 起落架/着舰钩 | `GearDeployment`/`HookDeployment` 线性缩放阻力面积（0.200 / 0.030 m²） |
| 机翼折叠 | 外翼/副翼/外侧缝翼/翼尖挂架面积与阻力乘 `max(cos(fold),0.02)`，副翼在折叠 >2° 时锁定回中，折叠附加钝体阻力 `0.30·sin²(fold)` |

静止、无偏转、收起起落架状态（`FCosmAirframeControlState{}`）是 Aero Lab 与探针的默认“干净构型”。

### 4.3 标定结果（自动化实测，见 §6）

| 指标 | 实测 |
|---|---|
| M0.3 零升 CD | **0.02521**（与 `(0.855+0.010×8.18)/37.16` 一致） |
| 跨声速峰值 CD / M1.6 CD | M1.05 **0.0573**、M1.6 **0.0410**（AeroLab 扫描峰值 0.0783 @ M1.20，含升致阻力/后体干扰） |
| 升力线斜率 | M0.8 **3.91/rad**；M1.6 **2.66/rad**（68%） |
| 静稳定裕度（MAC） | M0.3 **0.0818**、M0.8 **0.0841**、M1.6 **0.0604**；AeroLab 5 km M0.8 报告 **0.1391 MAC**（含 LEX/全分区耦合口径） |
| 增升装置 | M0.3 α=12°：干净 CL 0.823 → 襟翼 30°+缝翼 19° CL **0.908**（+10.3%），阻力增加 >8%；AeroLab 干净构型扫描峰值 **1.612**（含 LEX 涡升力），30° 时降至 1.281 |
| 11 km 配平包线（15,380 kg） | M0.8：AoA 5.71°、平尾 −2.02°、CL 0.379、CD 0.0447、L/D **8.49**、阻力 **16.8 kN**；M1.6：AoA 2.13°、平尾 +0.11°、CL 0.101、CD 0.0413、L/D **2.44**、阻力 **62.3 kN**；M2.0：AoA 1.88°、CL 0.068、CD 0.0329、L/D 2.06、阻力 **77.5 kN** |
| 推力-阻力 | 11 km 满加力：M1.6 **65.5 kN > 62.3 kN**（可维持并略加速）；M2.0 **41.5 kN < 77.5 kN**（不可维持）→ 实用最大速度落在 M1.6–1.8，升限约 15–17 km（满加力静推重比 1.044） |
| Aero Lab 5 km M0.8 6° | q 27,901 Pa、Cd 0.0463、Cl 0.4210、Cm −0.0305、pitch margin 0.1391 MAC；释放响应 120/240 Hz 收敛一致、无步长限制 |

模型边界：无粘 CFD/风洞逐点校准；机翼/尾翼无弯扭与翼型厚度；无进气道总压恢复、附面层干扰、非对称失速/尾旋、地效与抖振；`AirframeLoads` 中 LEX/平板面板等按等效面积计。

## 5. 可动部件与操控系统

### 5.1 源模型 111 个动画组的覆盖

| 机构组 | 组件（数量） | 驱动方式 |
|---|---|---|
| 主飞行控制 | 副翼 L/R（2）、襟翼 L/R（2）、前缘缝翼内/外 L/R（4）、平尾 L/R（2）、方向舵 L/R（2） | FBW 目标 → 作动器速率限幅 80/20/25/60/50 °/s（实际 5 组） |
| 减速板 | `Brake.Dorsal` + `Brake.Strut` + `Brake.Rod`（3） | 54°，1.8 s；J 键切换（地面抑制） |
| 起落架 | 主支柱 L/R、前支柱，膝部 L/R，缓冲支柱 L/R/N，防扭臂 L/R/N，轮架 L/R，机轮 L/R/N.L/N.R，前轮转弯 `Steer.N`，发射杆，前起落架撑杆 `NoseStay.Sleeve/Stem`，10 个舱门 + 3 个预舱门（34） | 三阶段时序：0.7 s 开门 → 2.2 s 收放 → 0.7 s 关门；G 键；地面禁止收起；收起后轮式接触自动切换为机腹凸包接触 |
| 座舱盖 | `Canopy.Frame`、`Canopy.Lift.L/R`、`Canopy.Jack.L/R`（5） | U 键，3.5 s；仅地面可开；关闭自动收梯 |
| 登机梯 | `Ladder.Swivel`、`Ladder.Steps`（2） | N 键，2.2 s；需座舱盖已开且停机 |
| 着舰钩 | `Hook`（1） | H 键，1.5 s；空中/地面均可 |
| 机翼折叠 | `Wing.Outer.L/R`（2） | Y 键，7 s；仅停机、油门怠速、地面锁定可折/展；空中抑制；折叠时副翼锁定、增阻减升 |
| 发动机 | 24 片喷口鱼鳞 `Petal.*` + 24 片密封 `Seal.*`、风扇 L/R、涡轮 L/R（52） | 喷口 5.7° 随油门 4/s 调度；转子随 N1 旋转（2.2 rev/s） |
| 缓冲/机轮 | 已含于起落架（Oleo 压缩 0→0.58，机轮滚转按地速/半径 0.367 m） | 停机压缩/滚动自动驱动 |

111 个组件均为独立局部枢轴网格，运行时按 `CosmFA18DArticulation` 表层级拼装：`relative = RestLocal × Delta(channel)`。目录/VAB 仍显示单网格 `SM_fa18d`；飞行时 `AVessel::RebuildAircraftArticulationVisuals()` 用单位缩放根节点替换目录网格，挂载 `SM_fa18d_body` + 111 个组件。修改目录网格不影响物理/气动；修改物理/气动不影响视觉拼装。实测飞行可视外包络与真实机体同一量级（AABB 4.78 × 11.47 × 17.07 m、中心偏差 ≤0.08 m，防止把米制局部网格误乘 `SizeM`，见 §6.4）。

### 5.2 FBW 与飞行动力学耦合（`CosmVesselActor::StepAttitudeControl` / `CosmFA18DSystems.cpp`）

- `bFlightControlSurfaces` 只对 `fa18d` 为真。`StepAttitudeControl` 仍生成期望总力矩 `RequestedTotal`；`CommandAircraftPrimaryControls` 将需求力矩按 `q·S·MAC/span` 归一化为平尾/副翼+差动平尾/方向舵指令，并叠加杆量前馈（俯仰/滚转 0.65、偏航 0.55）保证杆量持续偏转时舵面真实可见且持续产生气动力；作动器以 60/80/50 °/s 速率限幅跟踪。动态压力低于 1.5 kPa 时权限门控平滑到 0，由反作用轮接管（静止/低速安全）；滑跑抬轮沿用 45–70 m/s 俯仰门控。
- 气动解算使用 `FCosmAeroFlow::Airframe` 实际偏转；反作用轮残差为 `RequestedTotal − 推力力矩 − LastAero.TorqueLocalNm`，不再与气动舵面“对打”。地面抬轮实测：前轮在 70.1 m/s 抬起，101.8 m/s 离地，最大俯仰 17.7°。
- 方向舵 ±25°（模型 `preview`），平尾 −24°（TEU）/ +20°（TED），副翼 −25°…+42°（滚转 ±21°，HALF 时最大下垂 15°、FULL 24°）；襟翼 HALF 30°/FULL 39°；缝翼 12°（地面 HALF/FULL）或按 AoA 最大 19°，M>1.2 收上；后缘襟翼 M>1.0 收上；250 kn 以下按速度调度。
- 起落架：新增 `AreAircraftWheelsUsable()`（`GearPosition ≥ 0.98` 且手柄 DOWN）；收起/收放过程中 `bGear` 走机腹多凸包接触；着地冲击仍只取法向分量。放下状态阻力面积 +0.200 m²，着舰钩 +0.030 m²。

### 5.3 按键与界面

| 操作 | 按键 | 界面 |
|---|---|---|
| 起落架收放 | **G**（仅空中可收起；地面提示拒绝） | 底部 HUD「F/A-18D SYSTEMS」面板 `GEAR [G]` |
| 襟翼 AUTO/HALF/FULL 循环 | **F** | `FLAPS [F]` |
| 减速板 | **J**（地面抑制，空中切换，WOW 自动收） | `BRAKE [J]` |
| 着舰钩 | **H** | `HOOK [H]` |
| 座舱盖 | **U**（仅地面可开；关盖自动收梯） | `CANOPY [U]` |
| 登机梯 | **N**（需座舱盖已开、停机） | `LADDER [N]` |
| 机翼折叠/展开 | **Y**（仅停机、油门怠速；空中抑制） | `WINGS [Y]` |
| 飞行控制面 | 方向键（俯仰/偏航）、A/D（滚转）；W/S 油门 | 按 F 键切换襟翼，HUD 实时显示状态行（GEAR / FLAPS / SLATS / BRAKE / HOOK / CANOPY / LADDER / WINGS） |

- 新增 `CosmInputRouterComponent` 动作 `AircraftGear/AircraftFlaps/AircraftBrake/AircraftHook/AircraftCanopy/AircraftLadder/AircraftWingFold`；G/F/Y 与既有 `LandOnSurface/ReturnToSurveyPawn/DemoReturnToBase` 共用物理键，既有处理函数在“驾驶带飞行控制面的飞机会话”中提前返回，确保一次按键只触发一个动作。虚拟控制面板（0 键）与底部 HUD 都提供 `SCosmAircraftControls` 可点击按钮，鼠标与键盘等价。
- 仅对 `HasFlightControlSurfaces()` 飞船生效；对火箭/`f35a` 按 G/F/Y 等仍是原行为。F/A-18D 没有 RCS 喷口，H/J/L 的 RCS 平移轮询不会与快捷键冲突。

## 6. 资产/数据校验与自动化测试

### 6.1 离线与导入

| 检查 | 结果 |
|---|---|
| `python Tools/PartSystem/validate_part_identity_registry.py` | **PASS**：133 identities = 84 active legacy + 12 active opaque + 37 reserved；X0 30 件 |
| `python Tools/PartStudio/validate_fleet.py fa18d` | **PASS**：1 models, 35,765 triangles |
| `python Tools/PartStudio/validate_fleet.py --ue fa18d` | **PASS**：1 models, 35,765 triangles; UE packages bound |
| `python Tools/PartStudio/validate_fleet.py --ue` | **PASS**：124 models, 2,388,797 triangles; UE packages bound |
| `build_fa18d_hulls.py` | 21 包、1,174 顶点、88.44 m³、覆盖 99.773%、最大外露 0.0201 m、镜像误差 0.000000 m |
| `import_fleet.py` (`COSM_FLEET_IDS=fa18d`) | `/Game/CF25/SM_fa18d.uasset`：8 槽、35,765 三角面、DOP10Z 凸包碰撞 |
| `import_fa18d_parts.py` | **FA18D IMPORT PASS: 112 meshes**（`SM_fa18d_body` + 111 组件，`Content/CF25/fa18d` 合计 4,368,801 B） |
| 凸包/气动表生成脚本断言 | 38 组件；升力面积 37.16 m²、零升阻力面积 0.855 m²、波阻 1.120 m² 严格求和；静止枢轴层级最大误差 6.4 µm |

### 6.2 自动化测试（本机实测）

| 命令/过滤 | 结果 | 日志 |
|---|---|---|
| `RunTests.ps1 -TestFilter "CosmFoundry"`（全量编辑器，隔离工程目录 `fa18dproj` 使用最终构建） | **PASS 319/319** | `Saved/Logs/Tests-20261231-190504.log` |
| `RunTests.ps1 -TestFilter "CosmFoundry.Part.FA18D+CosmFoundry.AeroLab.FA18D+CosmFoundry.Part.CF25R+CosmFoundry.Part.CatalogConsistency"` | **PASS 6/6** | `Saved/Logs/Tests-20261231-183131.log` |
| `RunTests.ps1 -Game -TestFilter "CosmFoundry.Flight.FA18DSystems"`（最终构建，含可视包围盒断言） | **PASS 1/1** | `Saved/Logs/GameplayTests-20261231-190425.log` |
| `RunTests.ps1 -Game -TestFilter "CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch+CosmFoundry.Flight.FA18DSystems"`（最终构建） | **PASS 4/4** | `Saved/Logs/GameplayTests-20261231-190607.log`（`AssemblyLaunch`、`F35ALaunch`、`F35ASupersonicPass`、`FA18DSystems` 均 `Success`） |

新增测试覆盖：

- `CosmFoundry.Part.FA18D.Catalog`：公开参数、T/W 1.044、续航 460 s、四点轮地接触/轮距/轴距、21 凸包（1,174 点/88.44 m³/极值/严格镜像）、38 分区面积与阻力/波阻分账。
- `CosmFoundry.Part.FA18D.Aero`：零升 CD、跨声速峰/超声速衰减、升力线斜率衰减、静稳定裕度（M0.3/0.8/1.6）、平尾/副翼+差动平尾/方向舵/襟翼+缝翼/减速板/起落架/着舰钩/折叠翼/LEX 涡升力/12 g 限幅、11 km M0.8/1.6/2.0 配平与推力-阻力包线。
- `CosmFoundry.Part.FA18D.Articulation`：111 描述符、父索引顺序、通道全覆盖、外翼/副翼/减速板/机轮/缓冲支柱的枢轴与符号约定。
- `CosmFoundry.AeroLab.FA18D`：AeroLab 参考量（37.16 m² / 3.512 m）、5 km M0.8 6° 系数（Cd 0.0463、Cl 0.4210、Cm −0.0305）、pitch margin 0.1391 MAC、61 点阻力/升力扫描（峰值 Cl 1.612、M1.2 阻力峰）、120/240 Hz 释放（601/1201 样本、无步长限制、收敛一致）、CSV 行。
- `CosmFoundry.Flight.FA18DSystems`：VAB 建机与统计、跑道停机、111 个可动网格加载、飞行可视分层包围盒（见 §6.4）；G/F/J/H/U/N/Y 键与地面联锁（地面不能收轮、地面不能开减速板、未开盖不能放梯、空中不能开盖/折翼）；停放状态折叠/展开/开关盖/钩/梯完整时序；W 满油门滑跑、70.1 m/s 抬前轮、101.8 m/s 离地；空中 G 收轮（0.7+2.2+0.7 s 三阶段）；空中 J 减速板（54° 板在 5.5 s 时 46.5°、阻力 28.0 kN）、H 着舰钩；Up/A 杆量驱动平尾 TE-up 与副翼差动（实测平尾 −10.5/−20.8°、副翼 +13.6/−13.6°）；再次 G 放轮并锁闭舱门。

### 6.3 静默/并发说明

本轮期间 `E:\uep\CosmFoundry-DocsMain` 同时有另一会话运行的编辑器 `-game` 实例并会覆盖共享 `Binaries`。为保证验证可重复，本次 C++ 在完整源码副本 `C:\Users\meowb\AppData\Local\Temp\opencode\f35build` 使用同版本 bundled .NET UBT 编译（`-DisableLiveCoding -NoHotReloadFromIDE -NoUBA -NoMutex -Log=...`）：全量 UHT 后 132 个动作在 `ubt_fa18d12.log` **Result: Succeeded**（548.08 s）；加入 `GetAircraftArticulationLocalBounds()` 厘米→米换算修订后的增量构建 `ubt_fa18d13.log` 为 4 个动作（重编 `CosmFA18DVisuals.cpp`、重链 `UnrealEditor-CosmVessel.dll/.lib`、写 target）**Result: Succeeded**（6.85 s）。编译输出复制到主仓与隔离工程目录 `C:\Users\meowb\AppData\Local\Temp\opencode\fa18dproj`（`Plugins/CosmVessel/Binaries` 为本次构建，其余工程目录通过 junction 复用主仓内容）后运行编辑器与游戏测试；测试日志与实时双监控窗口写回主仓 `Saved`。测试前确认双监控进程仍在（**CosmAeroMonitor**、**CosmFlightMonitor**，含 PID 47832/46256 及 19:04 前后复跑的实例），由 `RunTests.ps1` 校验并保持 `-CosmStream`；测试期间保留两个窗口。主仓 `Binaries` 中的 DLL 属共享输出，交付时若被并行会话再次覆盖，请以源码重编译为准。

### 6.4 可视包围盒复跑（最终构建）

`CosmFoundry.Flight.FA18DSystems` 在最终构建（`ubt_fa18d13.log`）下 **PASS 1/1**，日志 `Saved/Logs/GameplayTests-20261231-190425.log`：

```text
[307]LogTemp: CosmFA18D: Vessel_1 articulated visuals: 111/111 components
LogAutomationController: F/A-18D visual bounds: centre (-0.06, -0.08, 0.00) extent 4.78 x 11.47 x 17.07 m
```

- 断言：111 个组件实例均已挂载；`GetAircraftArticulationLocalBounds()` 返回的单位缩放根节点下 1 个机体 + 111 个组件的合并局部包围盒，中心距部件原点 < 0.20 m，尺寸 X 4.4–4.9、Y 11.2–11.75、Z 16.8–17.3 m。
- 实测中心 `(-0.06, -0.08, 0.00) m`，尺寸 `4.78 × 11.47 × 17.07 m`；X/Y 比目录标称包络（4.660 × 11.430 × 17.067 m）大约 12 cm/4 cm，是因为 `UStaticMesh::GetBounds()` 为含旋转组件逐件轴对齐包围盒的并集，而非顶点级紧包络；Z 与标称一致，证明米制局部网格没有被 `SizeM` 再次缩放。
- 该次运行同时复验：起飞滑跑/抬轮/离地、G 起落架收放三阶段、J 减速板、H 着舰钩、U/N/Y 地面/空中联锁、Up/A 杆量下的平尾与副翼偏转（实测值与 §6.2 一致），以及最终构建下的四玩法回归 `GameplayTests-20261231-190607.log` 4/4 通过。

## 7. 已知限制与后续

- 气动是 38 分区工程模型：NASA 几何/面积与公开包线用于标定，无 F/A-18D 的逐点风洞/CFD 对比；无翼型弯扭、激波-附面层干扰、进气道畸变、非对称失速/尾旋、抖振、地效。
- 发动机合并为单油门总推力 157.4 kN；无左右发独立失效、加力点火分段/尾焰视觉（涡扇喷口仅随油门调节 5.7° 鱼鳞片与转子）；`Isp=1500 s` 是游戏标定，不是实测 TSFC。
- 可动部件仅实现运动学/气动/接触耦合：无液压/电气故障、舱门/舵面卡阻、超速吹损、轮胎爆胎/侧滑力、前轮转弯对地面摩擦的方向性修正、拦阻索物理；登机梯/座舱盖/机翼折叠在地面停放时可用，空中受联锁保护；`bWingsFolded` 折翼后若强行滑跑仅靠气动惩罚，不阻止起飞（联锁已阻止飞行中折翼）。
- 减速板/起落架/襟翼等**系统选择状态未写入存档**（沿用旧存档格式，读档后恢复到初始：起落架放下、襟翼 HALF、系统收拢）；飞行中保存/读取会丢失这些手柄状态。
- VAB 预览使用静止收拢姿态的静态单网格，不随编辑器内系统切换实时折叠；飞行内才切换 111 组件实时拼装。
- 未做人工实机试玩、渲染窗口验收与打包发行版；全量编辑器 319 项与上述 4 项游戏内回归已通过，其余基线场景（完整 Game 基线/渲染 MachPass）未在本轮重跑。
- 源模型 197 万三角面被抽稀到目录 35,765 面 + 可动 119,463 面；极小紧固件/座舱内件细节为性能做了 4–10% 面数保留。

## 8. 复现命令

```powershell
# 资产重建
& "E:\blender\blender.exe" --background --python Tools/PartStudio/build_fa18d.py -- `
  --source Art/CF25R/fa18d/FA18D_source.blend --out Art/CF25R/fa18d --tris 120000 --full-tris 39000 --samples 20
& "E:\blender\blender.exe" --background --python Tools/PartStudio/export_fa18d_mesh.py -- `
  --blend Art/CF25R/fa18d/FA18D_source.blend --out Art/CF25R/fa18d/work/fa18d_detailed
python Tools/PartStudio/build_fa18d_hulls.py
python Tools/PartStudio/generate_fa18d_airframe_table.py
python Tools/PartStudio/generate_fa18d_articulation_table.py
python Tools/PartStudio/validate_fleet.py --ue fa18d   # 另见完整 --ue：124 models
python Tools/PartSystem/validate_part_identity_registry.py

# UE 导入（主仓 Content 已包含本次产物；重跑时执行）
$env:COSM_FLEET_IDS='fa18d'
& "E:\UE\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" (Resolve-Path CosmFoundry.uproject).Path `
  -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$(Resolve-Path Tools/PartStudio/import_fleet.py).Path" `
  -unattended -nullrhi -nop4 -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0
& "E:\UE\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" (Resolve-Path CosmFoundry.uproject).Path `
  -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$(Resolve-Path Tools/PartStudio/import_fa18d_parts.py).Path" `
  -unattended -nullrhi -nop4 -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0

# 构建与测试（需先关闭占用 Live Coding 的编辑器）
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Part.FA18D+CosmFoundry.AeroLab.FA18D"
.\Scripts\Test\RunTests.cmd -Game -TestFilter "CosmFoundry.Flight.FA18DSystems+CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch"
```

实现索引：`Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselAero.h`、`CosmVesselTypes.h`、`CosmVesselActor.h`；`Private/CosmVesselAero.cpp`、`CosmVesselActor.cpp`、`CosmVesselPartCatalog.cpp`、`CosmFA18DSystems.cpp`、`CosmFA18DVisuals.cpp`、`CosmFA18DAirframe.inl`、`CosmFA18DCollisionHulls.inl`、`CosmFA18DArticulation.h/.inl`；`Source/CosmFoundry/Private/CosmInputRouterComponent.cpp`、`CosmPlayerController.cpp`、`SCosmAircraftControls.h/.cpp`；测试 `Private/Tests/CosmFA18DAircraftTest.cpp`、`Source/CosmFoundry/Private/Tests/CosmFA18DGameplayTest.cpp`、`CosmAeroLabFA18DTest.cpp`。

> 后续修复（2026-12-31）：真实几何气动整机力偶现已完整写入载荷账本（修复升力平行的偏航力矩丢失），SAS OFF 松杆后副翼/平尾/方向舵自动回中；新增 `CosmFoundry.Part.FA18D.CoupleLedger` 与 `CosmFoundry.Flight.FA18DStability`。详见 `Docs/Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md` 第 9 节。
