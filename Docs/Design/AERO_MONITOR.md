# Aero Monitor 游戏外气动监测程序

Aero Monitor 是类似 [FlightMonitor](../Performance/FLIGHT_MONITOR.md) 的**游戏外独立监测程序**：独立 WinForms 窗口（.NET Framework 4.x，`Saved/Tools/CosmAeroMonitor.exe`），由 `Tools/AeroMonitor/Start.cmd` 构建并启动。它不启动 Unreal、不是游戏进程、不与游戏建立端口或内存通信，只以只读方式跟随 `UCosmFlightAeroRecorder` 写出的实时飞行气动 CSV、几何旁文件，以及可选的 `Saved/Telemetry/Flights/` 遥测日志，因此可与游戏并排、放在副屏或事后离线回放。

窗口包含四个可切换视图（顶栏页签、`Tab` 循环、`1`/`2`/`3`/`4` 直选）：

- **FLOW / 2D · 3D 气流演示**（默认）：左半 2D 侧视气流、右半可拖动旋转的 3D 火箭气流；支持 `TEMP HEAT` / `LOAD HEAT` 着色切换；显示实时 `CP−COM` 稳定间隔，可点选部件查看详情卡。
- **TELEMETRY / 遥测曲线**：Mach、动压 q、AoA/侧滑、极线四个曲线图；联动遥测事件以虚线/菱形标在时间曲线上，时间轴显示制导阶段色带；图内悬停显示样本十字线与读数浮框，点击曲线可跳到对应时刻。
- **PARTS / 热 · 结构 · 逐件**：逐件载荷/蒙皮+热芯温度/烧蚀/质量/力矩表（可按 LOAD/TEMP/MOMENT/ORDER 排序），以及热、结构、姿态/轨道、质量/燃料、联动遥测和事件面板；行 hover/点击显示部件详情卡。
- **CFD / SU2 离线参考**（`--view cfd`）：读取离线 SU2 RANS 后处理得到的 `*.cfd.json`，显示规范原形（当前为 M0.3/M2.0 圆柱横流）的 Mach 场热图/等值线、表面 Cp 环、`Cp–θ`、中心线 Mach 与 `CD–iteration` 收敛曲线；**不是当前飞船的 CFD，也不参与实时气动求解**。

无论哪个视图，顶部指标卡、告警胶囊、右侧飞行器/气动力/会话信息与底部时间轴都保持显示；会话统计行与告警胶囊可点击跳到对应峰值/告警样本。

![Aero Monitor 实时监测（再入段，FLOW 视图，TEMP HEAT）](../Verification/AeroMonitorFlowExt.png)

## 飞行可视：2D / 3D 气流演示

两个气流图都是**由实时遥测驱动的几何气流示意（geometric flow guide）**，不是 CFD/压力场求解：来流方向由 `aoa_deg` 与 `slip_deg` 决定，流线按火箭投影轮廓做几何偏转，速度由外部播放相位驱动（随 Mach 加快），激波线按 Mach 角 `asin(1/M)` 绘制。3D 姿态由 CSV 的箭体系角速度 `omega_*_rad_s` 逐步积分得到四元数，让火箭在相机/气流参考系中按真实角速度翻滚；力矢量使用 `LastAero` 的真实方向与分量。

### 着色模式（FLOW 视图顶栏 `TEMP HEAT` / `LOAD HEAT`）

- **TEMP HEAT（默认）**：2D/3D 每个部件按该件温度 `part_temps_k` 热着色：300 K 蓝灰 → 500 K 棕黄 → 800 K 橙 → 1100 K 红 → 1500 K 近白；缺少逐件数据时改用 `critical_k`（旧版 CSV 则回退到部件名配色）。隔热盾部件温度超过 600 K 时叠加橙/黄发光晕（2D 轮廓外扩椭圆，3D 在面片之前绘制半透明光晕），并随温度提亮。
- **LOAD HEAT**：按逐件气动力模长相对当前最大受力部件热着色（深蓝 → 青绿 → 琥珀 → 红 → 白）；3D 额外绘制受力最大的至多 4 个部件的力矢量箭头与 `F<序号> <载荷>` 标签，便于定位主承力部件。
- 着色模式只影响显示，不改变 CSV 数据；快照 JSON 的 `color_mode` 记录当前模式。

### FLOW 2D / 火箭气流（侧视）

- 侧视平面（箭体 Z–X）：水平为箭体 +Z（机头朝右），竖直为 −X（上为正）。几何来自记录器的部件快照（圆筒/锥段按半径与端面绘制，整流罩/翼面为多边形），无快照时使用内置示意火箭。
- **流线**：按迎流方向沿投影轮廓绕流；靠近箭体的流线由蓝转青并收束，亮色短划随相位沿流线移动，流线末端带方向箭头。真空（q ≤ 0.5 Pa 且 M < 0.05）或极低速时关闭流线并给出提示。
- **超声速激波**：M ≥ 1.05 时从迎流最前点画出 ±Mach 角的虚线激波并标注 `SHOCK μ`。
- **尾流摆动**：|AoA| > 12° 时下游流线出现分离摆动，幅度随攻角增大。
- **推力尾焰**：油门 > 2% 且推力 > 1 kN 时在尾部绘制闪烁尾焰。
- **姿态与力矢量**：从质心（COM，金色十字）画速度矢量 `V`（蓝色虚线箭头）与 AoA 圆弧；自压心（CP，蓝色菱形）画阻力 `D`（琥珀）与升力 `L`（青）。方向取自 `drag_dir_*` / `lift_dir_*` 在 Z–X 平面的投影（旧 CSV 回退到气流/AoA 构造），长度按 D/L/T 最大值开方缩放；自尾部沿 +Z 画推力 `T`（紫）。字母标签自动避让。右上角读数给出 `V / DRAG / LIFT / THRUST` 当前值，第二行显示 `TEMP/LOAD HEAT · ω x y z (rad/s)`。
- **CP−COM 与部件点选**：CP 与 COM 之间有虚线连线并标注 `CP−COM ±x.xx D`（`(COM.z−CP.z)/D`，正值表示 CP 在 COM 之后/稳定方向；仅在 `Drag+Lift>0.5 N` 时显示）；鼠标悬停部件显示虚线高亮与详情卡，点击钉选（实线薄荷绿高亮），`ESC` 或点击空白清除；点选同时作用于 2D/3D 与 PARTS 表。
- 画布底部与卡片页脚显示 Mach、q、AoA、Slip、ω 与视图说明。

### FLOW 3D / 火箭气流（可旋转）

- 软件光栅化的 3D 展示：由部件位置、尺寸、四元数生成盒体（翼面、方体件）或 12 边棱柱/锥台（圆形件），按面深度排序 + 双面漫反射着色；颜色按着色模式取热图或逐件载荷热图（无扩展列时回退部件名配色）。
- **真实姿态**：从 `omega_x/y/z_rad_s`（箭体系 rad/s）对样本序列积分 `q_next = q_prev ⊗ exp(ω·Δt/2)`（前后样本角速度平均）；姿态与气流方向一起变换到渲染参考系，模型绕几何中心真实翻滚；样本间隔 ≤0 或 >5 s 时冻结上一姿态。首样本/无角速度样本为单位姿态（旧 35 列 CSV 不旋转）。
- **3D 流线**：在垂直来流方向的 5 圈 × 8 方位流线上做轮廓偏转与尾流摆动，按相机深度分为火箭后/前两层分别绘制（前层半透明叠加）；轮廓切片沿渲染系来流方向、由旋转后的部件包围盒投影生成。M ≥ 1.05 时从迎流最前点绘制 8 条虚线激波锥。
- **真实力矢量**：从 CP（无 CP 时从 COM）沿 `drag_dir_*` / `lift_dir_*` 旋转到渲染系后的方向画 `D`/`L` 箭头，并标注真实载荷值；沿箭体 +Z 画推力 `T`；旧 CSV 无方向列时按气流方向回退。LOAD HEAT 模式叠加逐件力箭头（见上）。
- 标出 COM（金十字）与 CP（蓝菱形）的 3D 位置及标签，并绘制 CP−COM 连线与 `CP−COM ±x.xx D` 标签；左下角坐标三轴 `Z`/`V`/`F` 保留；热面或 2D/3D 点选部件以薄荷绿描边高亮并叠加 `PART DETAIL` 详情卡（名称、级段、flags/尺寸、蒙皮/热芯温度与限值、质量/燃料/烧蚀、力矢量、作用点/力臂、逐件力矩）。
- **操作**：在 3D 画布拖动左键旋转（水平绕竖轴、垂直俯仰），双击画布或 `RESET` 复位；点击部件可选中（拖动仍可旋转）；`AUTO`（默认开）让模型持续慢速自转，拖动时暂停自动旋转；`R` 键复位；滚轮在 FLOW 视图不生效（仅 TELEMETRY 调时间窗、PARTS 滚动逐件表）。

![FLOW 2D / 3D 气流演示（再入段 MAX Q，TEMP HEAT，16 部件）](../Verification/AeroMonitorFlowExt.png)

### 几何数据（`.parts.csv` 旁文件）

- 游戏端 `UCosmFlightAeroRecorder` 在每个飞行会话开始（及飞行中切换级段）时，把活动气动部件快照追加到与 CSV 同名的 `flight-aero-<时间戳>.parts.csv`：
  `vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags`
  共 19 列；坐标与 CSV 的 `cp_x_m/cp_y_m/cp_z_m` 同属箭体根坐标系（米）；`com_*` 为当前质心局部坐标（米）；`flags` 位掩码：1 圆形、2 锥、4 隔热盾、8 翼面、16 降落伞。
- 监测程序按当前样本的 `stage` 选择匹配的 `vessel_stage` 快照（没有精确匹配时取不大于该级段的最大快照，再退回最小快照），文件追加新级段时自动重读。
- 逐件温度/力/质量数组与活动 `AeroParts` 同序；监测程序优先按 `part_ids` 与 `.parts.csv` 的 `name` 对齐，数量与顺序一致时直接按索引对齐。旧会话没有 `.parts.csv`（或回放外部 CSV）时使用内置示意火箭（9 个部件：锥形头锥、上贮箱、级间段、芯级贮箱、发动机与 4 片尾翼），界面与快照会标注 `schematic`。

## PARTS / 热 · 结构 · 逐件视图

左栏 **PART LOADS / 逐件载荷与热**：

- 顶部 `SORT: LOAD / TEMP / MOMENT / ORDER` 排序切换。表格列：序号、`PART`、`STG`（部件级段）、`TEMP K`（首行蒙皮温度与占 `part_limits_k` 的百分比/温度条；次行 `core xxx K` 来自 `part_core_k`，`core —` 表示无热芯，`▲` 表示热芯高于蒙皮 5 K 以上即蓄热中）、`LOAD`（力模长与相对最大受力的载荷条）、`FORCE kN x/y/z`（`part_forces_n` 三分量，箭体系）、`MOMENT My`（逐件力矩 `r×F` 的 Y 分量，kN·m，`r = part_points_m − com`；次行 `|M|` 为力矩模长；符号着色 Amber 正/Blue 负）、`MASS/FUEL`（质量/燃料，t）与 `ABL`（已烧蚀质量，kg，次行）。
- `MOMENT` 排序按 `|r×F|` 降序；力矩/作用点用 `.parts.csv` 的 `com_*` 与 CSV 的 `part_points_m` 计算；无 `.parts.csv` 时使用示意 COM。
- 行 hover/点击：hover 或点选某行在表格与 2D/3D 高亮该部件，并弹出 `PART DETAIL` 卡片（见 FLOW 小节）；`MOMENT` 排序与力矩列让“哪一部件在贡献抬头/低头力矩”直接可见。
- 默认按受力降序显示；行数超过可见区时用鼠标滚轮滚动，底部显示可见行范围、总行数、最大逐件载荷与当前排序。
- 旧版 35 列 CSV 或缺少逐件列时显示不可用提示，不编造数据；若存在 `.parts.csv` 但无逐件数组，仅显示几何元数据。

右栏 **THERMAL · STRUCTURE · ORBIT / 系统**：

- 顶部告警胶囊：`NOMINAL`，或热/结构告警（`CHUTE HOT`、`OVERHEAT <part> <pct>%`、`HEAT <pct>%`、`JOINT OVERLOAD <pct>%`、`STRESS <pct>%`、`JOINT DAMAGE xN`）；同一摘要也显示在窗口标题栏状态胶囊右侧。
- `THERMAL / 热`：`CRITICAL`（`CriticalPartId`、`CriticalK/LimitK` 与热条）、`PEAK FLUX`（`PeakFluxWm2`、`HottestShieldK`）、`GAUGE`（飞船热表 `HeatTempK`、`HeatFluxWm2` 与 `CriticalShieldProtection01`）、`ABLATOR`（`AblatorFraction`、`TotalLossKg`、`ShieldCoverage`）、`CHUTE`（`bChuteTooHot`）。
- `STRUCTURE / 结构`：`MinJointStrengthN`、`GetLastJointUtilization()`（利用率条）与 `GetDamagedJointCount()`、会话最大利用率。
- `ATTITUDE & ORBIT`：三轴角速度 `omega_*`（rad/s 与 °/s 合速度）；`GetOrbitElements` 的 apo/peri/ecc/inc（或 `UNBOUND / ESCAPE`）与垂直速度 `vertical_mps`。
- `MASS & PROPELLANT`：湿质量、非燃料质量、有效载荷、当前级燃料/容量条，以及 `stage_fuels_kg` 的各活动级段燃料条。
- `LINKED TELEMETRY`：按 `vessel_guid + universe_sec` 匹配到的遥测文件、`Δt`，`sas_mode`、`guidance_kind/phase`、`node_dv_mps`、`ec/ec_cap`、`accel_mps2`、`heat_flux_wm2/heat_k`、`vertical_mps`、`apo/peri/ecc/inc`；无匹配时显示 `no match`。
- `EVENTS`：当前 GUID 在游标之前最近的至多 5 条 `*-events.csv` 事件（时间 `T+`、`[KIND]`、详情，警告事件琥珀/粉色）。

![PARTS 视图（再入段 MAX Q，逐件表 + 系统 + 联动遥测）](../Verification/AeroMonitorParts.png)

## CFD / 离线 SU2 参考视图

- **数据来源与目录**：`Tools/AeroCfd/export_cfd_view.py` 把真实 SU2 v8.6.0 RANS SST 输出的 `surface.csv`/`surface.vtk`、`vol_solution.vtk`、`history.csv` 转成紧凑 `*.cfd.json`（格式 `cosmfoundry.cfd.view.v1`）。`Tools/AeroReferenceData/cfd/` 已包含 `cylinder_m03`（M0.30，3000 步快照）与 `cylinder_m2`（M2.00，8000 步，CD≈1.47）两个 16384 四边形 O 网格算例。监测程序默认先找 `<EXE>\..\AeroLab\Cfd`（即 `Saved/AeroLab/Cfd`），为空时回退到仓库 `Tools/AeroReferenceData/cfd`；可用 `--cfd-dir <目录>` 显式指定、`--cfd-case <case>` 固定某算例。
- **左面板 `CFD REFERENCE / MACH FIELD`**：把规则 73×65 场网格按 Mach 着色成平滑热图（蓝→青→绿→黄→红→白），叠加等值线（M=1 声速线薄荷绿加粗）、按表面 Cp 着色的圆柱环、Mach 与 Cp 色标、`CASE / M / AoA / Re / cells / iter / CD` 元数据、算例备注与 `OFFLINE SU2 REFERENCE / PINNED|NEAREST MACH / NOT CURRENT VESSEL` 标识。M2 可见弓形激波与尾流；M0.3 为瞬时涡脱落尾流快照。
- **右面板 `SURFACE Cp / CASE DATA`**：顶部为算例切换卡片（点击固定），下方三张图分别为 `SURFACE Cp / THETA deg`（0–360° 表面压力系数）、`MACH / X/D (CUT Y/D 0.75)`（圆柱上方水平切线 Mach 分布）与 `CD / ITERATION`（收敛历史）。数据缺失时显示提示，不编造曲线。
- **选择逻辑**：未固定时按当前游标样本的 Mach 自动取最近算例（例如实时/回放 Mach 0.5 → M0.3，Mach 2.1 → M2.0）；点击页签栏 `◀ CASE` / `CASE ▶` 或按 `C` 循环并固定，点击算例卡片或 `--cfd-case` 也会固定；固定后不再随 Mach 改变。该选择只影响 CFD 参考视图，不改变任何飞行数据或记录。
- **快照/参数**：`--view cfd`（兼容 `reference`/`3`）进入该视图；快照 JSON 的 `view` 字段为 `"cfd"`，并新增顶层 `cfd` 对象（无数据时为 `null`）：`dir/loaded/case/title/solver/scheme/mach/alpha_deg/cd/cl/cp_min/cp_max/field_mach_min/field_mach_max/mesh_cells/iterations/surface_points/field_nx/field_ny/contours/selected_index/pinned/source_file`。
- **限制**：CFD 参考数据来自 16384 单元粗网格与有限迭代，仅用于离线可视化演示与模型对照，**不是网格收敛/风洞验证结果**，也不对应当前飞船几何；M0.3 为未平均的非定常尾流快照，M2 最后 2000 步 CD 在 1.47±0.03 间小幅波动。真实生产网格（对称半模、远场 30D、尾流加密）与风洞逐点对照仍在路线图 Phase 3。
- **验证**：`Tools/AeroMonitor/Test.ps1` 新增第 8 节：检查 `--view cfd` 快照 JSON（`cfd.case == cylinder_m2`、`cd≈1.471882`、128 表面点、73×65 场、5 条等值线、`pinned`）、未固定时按 Mach 自动选择 M0.3/M2.0，以及点击算例卡片固定 M0.3；PNG 快照非空。实测见 [AERO_CFD_VIEW_2026-12-29.md](../Verification/AERO_CFD_VIEW_2026-12-29.md)。

![Aero Monitor CFD 参考视图（M2.0 圆柱横流）](../Verification/AeroMonitorCfd.png)

## 界面

- **顶栏**：`AERO MONITOR / FLIGHT AERODYNAMICS MONITOR`、状态胶囊（`LIVE/IDLE/PAUSED/HISTORY/WAITING`）、告警胶囊、`冻结/继续`、`最新`、`打开回放`、`置顶` 与会话下拉（列出目录内全部气动会话 CSV，标注大小与修改时间，排除 `.parts.csv` 几何旁文件；可切换历史会话或选“跟随最新记录（实时）”）。
- **视图页签**：`FLOW / 2D · 3D 气流演示`、`TELEMETRY / 遥测曲线`、`PARTS / 热 · 结构 · 逐件`、`CFD / SU2 离线参考`（CFD 视图页签右侧带 `◀ CASE` / `CASE ▶` 算例切换）。
- **指标卡（6 张）**：MACH（空速）、动压 q（密度）、攻角 AoA（侧滑）、气动载荷（阻力/升力/过载 g）、阻力系数 Cd（`L/D` 与 `CdA=Cd·S_ref`）、质量（燃料/油门）。
- **TELEMETRY 视图（4 个图表）**：
  - `MACH / 马赫数`：Mach 随时间，M 1.0 虚线参考。
  - `DYN PRESS / 动压 q`：q（kPa）随时间，窗口内标出 MAX Q 三角标记。
  - `AoA / SLIP / 攻角与侧滑`：AoA（青）与侧滑角（粉）随时间，0° 基准线。
  - `POLAR / 极线`：页签切换 `Cd–Mach`、`Cl–AoA`、`Cm–AoA`，显示所选时间窗口内的轨迹与当前点。
  - 联动遥测事件在 Mach/q/AoA 图内以对应时间竖虚线 + 顶部菱形标记（警告粉/普通青绿）；时间轴条按联动遥测 `guidance_kind` 绘制阶段色带（ASCENT 蓝、LANDING 琥珀、RENDEZVOUS 紫、AUTO TRANSFER 薄荷绿、SCRIPT 灰、NODE BURN 粉），时间轴标题追加当前 `GUIDANCE/Phase`。
  - 图内悬停：鼠标在任意一个 plot 区域内移动时，按当前窗口吸附最近样本，绘制竖向虚线（极线图为样本点圆环）与 2 行读数浮框（`T+` 时间/高度 + 该图读数：Mach/V；q/Mach；AoA/Slip；极线 M·Cd / AoA·Cl / AoA·Cm），AoA/Slip 图同时圈出两条曲线上的样本点；悬停不改变游标。
  - 点击图内：点击任意 plot 跳到当前窗口内最近样本（实时模式下进入 `PAUSED`），时间窗随后以新游标结尾；极线图按 2D 像素距离取最近样本。
  - 时间窗口默认 120 s，滚轮在 15 / 30 / 60 / 120 / 300 / 600 / 1200 / 2400 s 间缩放。新会话从左侧向右延伸，超过窗口后滚动。
- **右栏**：
  - `VEHICLE / 飞行器与环境`：船名、GUID 前 8 位、级段与模拟时间、高度与垂直速度、大气密度/压力/温度、轨道 apo/peri 与倾角、推力/油门；右上显示天体名。
  - `AERO FORCES / 气动载荷`：阻力、升力、诱导阻力、载荷（kN）、力矩三分量（kN·m）、Cd/Cl/Cm、`DERIVED`（`L/D`、`CdA=Cd·S_ref`、过载 `g=LoadN/(m·g0)`、推重比 `T/W`）、`THERMAL`（临界温度/限值 + 峰值热流）、`SHIELD`（隔热盾最高温、烧蚀余量/损失、覆盖率）、`STRUCT`（接头利用率、最小接头强度、受损接头数）、`STAB`（`CP z`、`COM z`、`Δz=(COM.z−CP.z)/D`（正值为 CP 在 COM 之后/稳定方向，负值琥珀色）、`Δr` 横向偏置）、`REF`（参考面积 S、直径 D 与弹道系数 `β=m/(Cd·S_ref)`，t/m²）；右上状态标签 `NOMINAL` / `VACUUM`（q ≤ 0.5 Pa）/ `12 G LIMITER`（当前样本 `limited=1`）。小窗口下按高度自动压缩间距并优先保留热/结构行。
  - `SESSION / 记录与统计`：文件名、行数、跳过行数、时长、采样率、限幅行数、会话告警样本数（`alarm N (M crit)`，空间不足时自动压缩 meta 行）；整段会话的 `MAX MACH`、`MAX Q`、`MAX LOAD`（含 g 值）、`PEAK HEAT`、`PEAK TEMP`、`MAX STRESS`（均含时刻；有值行可点击跳到对应峰值样本）、文件最近写入时间。顶栏告警胶囊可点击跳到最严重告警样本（先取严重级别最高者，同级取 `CriticalRatio + JointUtilization` 加 `CHUTE HOT`/受损接头各 +4 加权评分最高者）。
- **时间轴**：整段会话的进度条。可点击/拖动定位样本（实时模式下自动进入 `PAUSED`，后台仍继续读取新行），双击或点 `最新` 回到实时。轨道上标出 12 g 限幅样本（粉色刻度）、MAX Q（琥珀）、MAX MACH（蓝）；轨道上方标出会话告警样本（警告琥珀、严重粉色小刻痕）；联动遥测事件以菱形刻度标在轨道下沿（警告粉色、普通青绿），联动遥测引导阶段以彩色底带铺在轨道上；上方浅色带表示当前图表窗口覆盖的区间。底部图例按可用内容动态排布（含 `alarm` 双色/单色图标）。

### 交互

| 操作 | 说明 |
| --- | --- |
| 点击顶栏按钮 / 会话下拉 | 冻结、回到最新、打开任意 CSV、切换置顶、切换会话 |
| 点击视图页签 / `Tab` | 在 FLOW、TELEMETRY、PARTS、CFD 之间切换（`1` TELEMETRY、`2` FLOW、`3` PARTS、`4` CFD） |
| CFD `◀ CASE` / `CASE ▶` / `C` / 算例卡片 | 切换并固定离线 CFD 参考算例（未固定时按当前游标 Mach 自动匹配最近算例） |
| FLOW 顶栏 `TEMP HEAT` / `LOAD HEAT` | 切换温度热图 / 逐件载荷热图（3D 同时显示前 4 个部件力矢量） |
| FLOW 2D/3D 点击部件 | 钉选/高亮该部件并显示 `PART DETAIL`；2D 点击空白清除选择 |
| 3D 画布拖动 / 双击 / `R` | 旋转视角 / 复位视角（默认 yaw 0.65 rad、pitch 0.42 rad） |
| 3D 标题栏 `AUTO` / `RESET` | 切换自动旋转 / 复位视角 |
| PARTS `SORT: LOAD / TEMP / MOMENT / ORDER` | 逐件表按载荷降序 / 温度降序 / 力矩模长降序 / 记录顺序排序 |
| PARTS 行 hover / 点击 | 显示 `PART DETAIL` / 钉选或取消钉选该行部件（2D/3D 同步高亮） |
| PARTS 滚轮 | 滚动逐件表（数据超出可见行时） |
| `ESC` | 清除部件选择/高亮 |
| 点击顶栏告警胶囊 | 跳到最严重告警样本（`PAUSED`） |
| 点击 SESSION 统计行 | 跳到 `MAX MACH` / `MAX Q` / `MAX LOAD` / `PEAK HEAT` / `PEAK TEMP` / `MAX STRESS` 所在样本（`PAUSED`） |
| 拖动或点击时间轴 | 定位历史时刻（`PAUSED`），图表、气流、逐件与右栏按该时刻重算 |
| 双击时间轴 | 回到最新（实时跟随并继续） |
| 滚轮（TELEMETRY 视图） | 缩放时间窗口 |
| 点击极线页签 | 切换 Cd–Mach / Cl–AoA / Cm–AoA |
| TELEMETRY 图内悬停 / 点击 | 显示最近样本的十字线与读数浮框 / 跳到该样本（`PAUSED`） |
| `[` / `]` | 跳到上一个 / 下一个会话告警样本（`PAUSED`，不循环） |
| 空格 | 冻结 / 继续（实时模式下继续会跳到最新并读取新样本） |
| `End` | 回到最新 |
| `Home` | 跳到会话首样本 |
| `←` / `→` | 单步移动时间游标（单步为 1 个采样） |
| `Shift+←` / `Shift+→` | 按 ±1.0 s 移动游标（取最近样本） |

## 状态与数据源

| 状态 | 含义 |
| --- | --- |
| `LIVE` | 跟随目录内最新会话，且文件 3 s 内有写入（游戏正在记录） |
| `IDLE` | 跟随最新会话但超过 3 s 无新写入（游戏暂停、轨道托管、飞船落地或已关闭） |
| `PAUSED` | 用户冻结/拖动时间轴；后台继续读取新样本，`最新` 或空格恢复 |
| `HISTORY` | 通过 `--file`、会话下拉或“打开回放”固定的文件/会话，不追加 |
| `WAITING` | 目录内尚无 CSV 或文件为空 |

数据读取细节：

- 每 125 ms 轮询目录，按修改时间选择最新的非空气动会话 `*.csv`（忽略 `*.parts.csv`）；跟随最新时如果游戏退出并开始新会话（新文件），自动切换并从头读取，同时切换对应的 `.parts.csv` 几何。
- 以 `FileShare.ReadWrite | FileShare.Delete` 打开文件，按字节偏移增量读取；只解析完整行（以 `\n` 结尾），半行保留在缓冲区等待下一次写入，不阻塞游戏端追加/刷新（0.5 s 或 8 KB）。
- **88 列 CSV** 保留旧 85 列位置。前 35 列按原契约解析，索引 35–84 的列表用 `|` 分隔，部件力和位置各用 `x:y:z` 三元组。索引 85–87 新增 `raw_force_n`、`raw_torque_nm`、`applied_scale`。限幅时标签显示实际施加比例，快照 JSON 的 `latest` 给出三个新字段。旧 35 和 85 列记录缺少这些值时不补造数据。详见[气动一致性方案](AERO_CONSISTENCY_PLAN.md)。
- `Cd/Cl/Cm`、参考面积/直径、CP 直接取 CSV 列（与 Aero Lab 同口径）；`limited` 为当步 12 g 限幅标记。逐件力为 `ApplyAeroLoads` 中 `SolveParts(..., &AeroForcesLocalN, &AeroPointsLocalM)` 经 12 g 限幅后的缓存（真空时为 0），作用点在箭体系局部坐标。
- 文件被截断/替换时自动重读；`.parts.csv` 仅在其长度或修改时间变化时重读。

### 联动遥测日志（`Saved/Telemetry/Flights/`）

- 纯监测程序读取，不改游戏写出的遥测文件或格式。默认目录从 `--dir` 上溯 `..\..\Telemetry\Flights`（即 `Saved/AeroLab/Flight` → `Saved/Telemetry/Flights`，或 `Saved/Tools` → `Saved/Telemetry/Flights`）；可用 `--telemetry-dir <目录>` 覆盖，便于回放外部目录。
- 解析 `flight-*-samples.csv`（29 列：`utc,universe_sec,vessel_guid,vessel,soi,altitude_m,speed_mps,vertical_mps,apo_m,peri_m,ecc,inc_deg,mass_kg,fuel_kg,stage,throttle,thrust_n,accel_mps2,q_pa,ec,ec_cap,heat_flux_wm2,heat_k,guidance_kind,guidance_phase,node_dv_mps,sas_mode,flags,state_version`）与同名 `*-events.csv`（`utc,universe_sec,vessel_guid,vessel,kind,warning,detail,mass_kg,fuel_kg`）。
- **对齐规则**：GUID 归一化为 32 位大写十六进制（忽略 `-`/`{}`/空格）；对当前样本在匹配 GUID 的遥测样本中取 `universe_sec` 最近者，`|Δt| ≤ 0.30 s` 才算 `linked=true`（遥测 0.25 s 采样，0.30 s 允许跨 10 Hz 气动样本的最近邻与刷新延迟）；`delta_s = telemetry_universe_sec - aero_universe_s`。`sas_mode` 映射 `OFF/STABILITY/PROGRADE/RETROGRADE/RADIAL OUT/RADIAL IN/NORMAL/ANTI-NORMAL/NODE/ANTI-NODE/TARGET/ANTI-TARGET`；`guidance_kind/phase` 映射 `ASCENT / LANDING / RENDEZVOUS / AUTO TRANSFER / SCRIPT / NODE BURN` 及对应阶段名（如 `GravityTurn`）。
- **找文件与尾读**：启动、切换气动会话或实时目录出现新遥测文件名时，按遥测文件修改时间与气动 CSV 修改时间的接近程度排序扫描全部 `*-samples.csv`，先做 GUID 文本快筛，再完整解析含目标 GUID 的至多 8 个会话/分段及其同名 `-events.csv`；之后按字节偏移增量尾读。这样历史回放即使目录内已有大量更新的其它会话遥测文件，也能找到原会话；多个匹配文件按时间合并去重。
- 显示/快照字段：`vertical_mps`、`apo_m/peri_m/ecc/inc_deg`（`bound` 时）、`accel_mps2`、`heat_flux_wm2/heat_k`、`ec/ec_cap`、`sas_mode`、`guidance_kind/phase`、`node_dv_mps` 与 `*-events.csv` 事件（时间轴菱形标记、PARTS 视图最近事件；`events_total` 为当前 GUID 事件总数）。无遥测目录/无匹配时显示 `no match`，不影响气动回放。
- CSV 列定义与游戏端实现见 [AERO_LAB.md](AERO_LAB.md#飞行气动实时记录)。

## 命令行参数

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `--dir <目录>` | `<EXE 目录>\..\AeroLab\Flight` | 实时会话目录（`Saved/AeroLab/Flight`） |
| `--file <CSV>` | 无 | 以 `HISTORY` 模式直接打开指定 CSV（可与 `--snapshot` 配合）；同目录同名 `.parts.csv` 自动加载 |
| `--telemetry-dir <目录>` | 从 `--dir` / EXE 目录推导 `Saved/Telemetry/Flights` | 联动遥测 `*-samples.csv` / `*-events.csv` 目录；显式指定时优先 |
| `--view <flow\|telemetry\|parts\|cfd>` | `flow` | 启动视图（`charts`/`0` = telemetry，`1` = flow，`2`/`thermal` = parts，`cfd`/`reference`/`3` = 离线 CFD 参考） |
| `--cfd-dir <目录>` | `<EXE>\..\AeroLab\Cfd`，空则回退 `Tools\AeroReferenceData\cfd` | 离线 CFD `*.cfd.json` 数据集目录 |
| `--cfd-case <case>` | 无 | 启动/快照时固定指定 CFD 算例（如 `cylinder_m2`、`cylinder_m03`）；未指定则按游标 Mach 自动匹配最近算例 |
| `--color <temp\|load>` | `temp` | FLOW 初始着色模式；`force` 等同 load |
| `--cursor <maxq\|maxmach\|秒>` | 末尾 | 初始/快照游标：取会话 MAX Q、MAX MACH 或距 T+秒 最近的样本（`--file` 立即生效；`--dir` 快照时生效） |
| `--select <part_id>` | 无 | 启动/快照时钉选指定部件（写入 `selected_part`，2D/3D/PARTS 与详情卡同步高亮；未知 ID 忽略） |
| `--hover <x>,<y>` | 无 | 快照自动化：按客户区像素坐标设置鼠标悬停（图表/部件/按钮/极线页签），JSON 输出 `hover`；不移动游标 |
| `--click <x>,<y>` | 无 | 快照自动化：按客户区像素坐标执行一次左键点击（图表跳转、行选部件、排序/视图等）后再保存快照；`open`/`session` 菜单在探针模式忽略 |
| `--topmost` | 关 | 启动时窗口置顶（顶栏 `置顶` 可随时切换） |
| `--size <W>x<H>` | `1360x900`（客户区） | 初始客户区大小，下限 1000×700 并受最小窗口约束（最小外框 1140×820） |
| `--snapshot <PNG>` | 无 | 载入至少 `--samples` 行后把窗口绘制到 PNG，并在旁边写同名 `.json` 摘要，随后退出 |
| `--samples <N>` | `1` | 快照前需要的最少行数（用于实测/自动化） |
| `--timeout <秒>` | `30` | 快照等待超时；超时退出码 2 |

快照 `.json` 保留原有字段（`mode`、`state`、`source`、`rows`、`skipped`、`cursor`、`window_s`、`view`、`color_mode`、`duration_s`、`geometry`、`stats`、`latest`），并扩展：

- `view` 现可为 `flow`/`telemetry`/`parts`/`cfd`；`cfd` 为当前离线 CFD 参考算例对象或 `null`（字段见上节，含 `dir/loaded/case/mach/cd/cl/cp_min/cp_max/field_mach_min/field_mach_max/mesh_cells/iterations/surface_points/field_nx/field_ny/contours/selected_index/pinned/source_file`）。`--view cfd` 时其余遥测字段照常输出。

- `stats` 新增热/结构/峰值扩展：`max_heat_flux_wm2`、`max_heat_flux_time_s`、`max_heat_flux_alt_m`、`max_critical_k`、`max_critical_k_time_s`、`max_hottest_shield_k`、`max_hottest_shield_k_time_s`、`max_joint_utilization`、`max_joint_utilization_time_s`，并为 `max_mach`/`max_q`/`max_load` 增加对应时刻字段 `max_mach_time_s`、`max_q_time_s`、`max_load_time_s`（相对会话起点秒；无该值时为 0）；告警轨迹字段 `alarm_samples`（告警样本数）、`critical_alarm_samples`（含严重告警的样本数）、`first_alarm_time_s`、`last_alarm_time_s`（相对会话起点秒，无告警为 0）。
- `hover`：未指定 `--hover` 时为 `null`；指定后为对象，字段为 `{"x":..,"y":..,"target":"chart|part|polar_tab|hit|none"}`；`target=chart` 时另含 `chart`（`mach`/`q`/`angles`/`polar`）、`chart_index`、`sample_index`、`time_s`；`target=part` 时含 `part_id`；`target=polar_tab` 时含 `tab_index`；`target=hit` 时含 `key`。探针坐标与 `--size` 布局对应。
- `derived`（当前游标样本的派生显示指标）：`ld_ratio`（`LiftN/DragN`，阻力过小或为 0 时为 0）、`cda_m2`（`Cd·S_ref`）、`ballistic_coeff_kg_m2`（`mass/(Cd·S_ref)`，CdA≤0 时为 0）、`load_g`（`LoadN/(mass·g0)`，g0=9.80665，质量≤0 时为 0）、`decel_g`（`DragN/(mass·g0)`）、`tw_ratio`（`ThrustN/(mass·g0)`）、`has_cp_offset`（`DragN+LiftN > 0.5 N` 且 CP 坐标非零、存在几何快照时为 true）、`cp_com_dz_m`（`COM.z−CP.z`）、`cp_com_dr_m`（横向偏置 `sqrt((CP.x−COM.x)²+(CP.y−COM.y)²)`）、`cp_com_margin_d`（`Δz/D`）、`cp_com_stable`（`has_cp_offset && Δz ≥ 0`）。
- `geometry` 新增 `com_m`（`[x,y,z]` 当前几何/示意质心）；其余字段与之前相同（`source` 为 `parts` 或 `fallback`、`vessel_stage`、`block_stage`、`part_count`、`max_radius_m`、`length_m`）。
- `latest`：标量与 CSV 列同名；列表列在 JSON 中为数组（`stage_fuels_kg`、`part_ids`、`part_temps_k`、`part_ablated_kg`、`part_limits_k`、`part_core_k`、`part_mass_kg`、`part_fuel_kg`、`part_forces_n` 为 `[x,y,z]` 数组、`part_points_m` 为 `[x,y,z]` 数组）。
- 顶层新增：`alarms`（`severity` 1 warning / 2 critical、`level`、`text`）、`parts`（逐件对象：`part_id/temp_k/ablated_kg/limit_k/core_k/mass_kg/fuel_kg/force_mag_n/force_n/point_m`，并新增 `arm_m`（作用点相对 COM 的力臂 `point_m−com`）、`moment_nm`（逐件力矩 `arm_m×force_n`，`[x,y,z]` N·m）、`moment_y_nm`（俯仰力矩 Y 分量））、`selected_part`（`--select` 指定或界面钉选的部件；未选中为 `null`；字段：`part_id/stage/flags/dims_m/sample_index/temp_k/core_k/limit_k/ablated_kg/mass_kg/fuel_kg/force_mag_n/force_n/point_m/arm_m/moment_nm/moment_y_nm`）、`thermal`、`structure`、`attitude`（`omega_*`、`omega_deg_s`、`quat_x/y/z/w`）、`orbit`（`bound/vertical_mps/apo_m/peri_m/ecc/inc_deg/stage_fuel_kg/stage_fuel_cap_kg/stage_fuels_kg/mass_nonfuel_kg/payload_mass_kg`）、`links.telemetry`（`dir/samples_file/events_file/linked/delta_s/sample/events_total/events`）。

## 构建与测试

- `Tools/AeroMonitor/Start.cmd` 调用系统 .NET Framework 4.x 64 位 `csc.exe`（`/target:winexe /optimize+ /codepage:65001`）编译 `AeroMonitor.cs`、`AeroDashboard.cs`、`AeroFlow.cs`（CFD JSON 读取引用 `System.Web.Extensions.dll` 的 `JavaScriptSerializer`），安装到 `Saved/Tools/CosmAeroMonitor.exe`；若旧 EXE 正在运行会先重命名再替换。
- `Tools/AeroMonitor/Test.ps1` 编译后使用隔离临时目录验证：① 实时跟随从旧会话自动轮换到新会话（含扩展列解析）；② 增量尾读、半行拼接、坏行计入 `skipped`、限幅样本与热/结构统计、告警轨迹统计及告警；③ `--file` 回放带逗号/引号船名且末尾无换行的 CSV、无遥测目录不联动；④ `.parts.csv` 多级段几何解析、`--view flow/telemetry`、`--cursor maxq/秒` 与快照 PNG/JSON；⑤ 扩展列：新 85 列字段、热/结构读数与告警、四元数积分姿态、LOAD 着色快照、逐件 JSON、`--telemetry-dir` 按 GUID+时间匹配遥测样本与事件、`--view parts`；⑤b 显示优化第一批：`derived`/CP−COM 派生指标、峰值时刻、逐件 `arm_m/moment_nm/moment_y_nm`、`--select` 选中的 `selected_part`（含热芯温度、flags/尺寸、力矩）及 1140×820 小窗口快照；⑥ 旧 35 列 CSV 兼容回放（无逐件/告警/姿态/联动伪造数据）；⑦ 交互分析：Mach/q/AoA/极线图的 `--hover` 探针（坐标→最近样本、JSON `hover`）、`--click` 图表跳转到 T+60 s 样本并更新游标/窗口、PARTS 行 hover/点击探针、告警轨迹 fixture（`alarm_samples=3`、`critical_alarm_samples=1`、首末告警时刻、时间轴告警标记与图例）；⑧ 离线 CFD 参考视图：`--view cfd --cfd-dir --cfd-case` 快照字段/PNG、最近 Mach 自动选择（M0.5→M0.3、M2.1→M2.0）与点击算例卡片固定。失败抛错，成功输出测试目录。
- 手动验收：运行 `.\Scripts\Test\RunGame.ps1 -Scenario reentry`，进入后按 `O` 打开游戏内 `AERO INFO / FLIGHT`，再运行 `.\Tools\AeroMonitor\Start.cmd --topmost`；FLOW 视图应显示记录器几何的 2D/3D 气流与热着色，`LOAD HEAT` 可看逐件受力热图/箭头，`Tab` 切到 PARTS 可看逐件表与联动遥测/事件。实测记录见 [AERO_MONITOR_2026-12-27.md](../Verification/AERO_MONITOR_2026-12-27.md)、[三项扩展验证](../Verification/AERO_MONITOR_EXTENSIONS_2026-12-28.md) 与 [显示优化第一批验证](../Verification/AERO_MONITOR_DISPLAY_2026-12-29.md)。

## 文件

| 文件 | 作用 |
| --- | --- |
| `Tools/AeroMonitor/AeroMonitor.cs` | 程序入口、参数与快照探针、CSV 发现/尾读/解析（89/88/85/35 列）、几何旁文件解析、遥测样本/事件联动、离线 CFD `*.cfd.json` 读取与选择、姿态积分、告警与告警轨迹、状态机、悬停/点击/键盘输入、快照导出 |
| `Tools/AeroMonitor/AeroDashboard.cs` | 顶栏/告警、视图页签、指标卡、遥测曲线（含悬停读数/告警刻痕）、右栏、PARTS 逐件表/系统面板、CFD 参考场热图/等值线/表面 Cp 与三张曲线、时间轴/事件 |
| `Tools/AeroMonitor/AeroFlow.cs` | 2D/3D 气流视图：几何模型、热图/载荷着色与隔热盾发光、3D 姿态与投影、流线/激波/尾焰/真实力矢量/逐件箭头、3D 轨道相机 |
| `Tools/AeroMonitor/Start.cmd` | 编译并启动（`--build` 只编译） |
| `Tools/AeroMonitor/Test.ps1` | 自动化验证脚本 |
| `Scripts/Test/RunAeroMonitor.cmd` | 仓库脚本入口包装 |

## 限制

- 监测数据完全来自飞行记录器（默认 10 Hz 模拟采样、0.5 s 刷盘）与遥测导出（0.25 s 采样、约 1 s 刷盘）；窗口刷新约 2 Hz 批量推进；不是独立的高频遥测通道。游戏暂停、进入轨道托管或关闭后不会产生新行。
- 2D/3D 气流为几何示意，不是 CFD：流线只按轮廓偏转、不求解压力场、粘性、真实激波或尾流；侧视 2D 只反映俯仰平面的投影（AoA 与 XZ 力分量）；3D 部件形状用盒体/棱柱近似真实网格。
- CFD 参考视图读取的是离线 SU2 规范原形结果（当前仅圆柱 M0.3/M2.0，16384 单元粗网格），不是当前飞船几何、不是实时计算，也未做网格收敛/风洞逐点验证；M0.3 为未时间平均的涡脱落快照，M2 的 CD 在最后 2000 步仍有 ±0.03 波动。不要将其当作飞行载荷或设计裕度依据。
- 3D 姿态由 `omega` 积分（无绝对姿态四元数列），长时间回放会有积分漂移；首样本姿态为单位四元数，历史样本缺少 `omega` 时不会旋转。3D 火箭以集成四元数绕几何中心旋转，不能替代游戏内真实姿态显示。
- 逐件温度为面平均蒙皮温度（`part_temps_k`）；JSON 另导出 `part_core_k`（-1 表示无热芯），PARTS 表的 `TEMP K` 列与 `PART DETAIL` 详情卡同时显示蒙皮温度与热芯温度（热芯高于蒙皮 5 K 标 `▲`）、限值、烧蚀、力、质量与作用点/力臂/力矩。热芯温度为零/负数或缺少该列时不显示热芯读数。没有隔热盾的飞船 `hottest_shield_k=0`、`shield_coverage=0`。
- 逐件力矩为监测程序按 `r = part_points_m − com` 与 `part_forces_n` 计算的 `r×F`（N·m），用于定位俯仰力矩贡献；COM 优先取同会话 `.parts.csv` 的 `com_*`，缺失时用内置示意 COM 并在界面标注 `schematic`。它不是游戏内刚体动力学积分结果，CP−COM 静稳定裕度 `Δz/D` 也只是基于当前 `cp_*` 与几何 COM 的 Z 向差值（正值表示 CP 在 COM 之后/稳定方向，未计横向偏置与气动阻尼）。
- `DERIVED` 中 `L/D` 取 `LiftN/DragN`（仅在小攻角线性区可作示意，非配平升阻比，也不含配平/配重影响）；过载/减速/推重比统一用 `g0=9.80665 m/s²` 与当前样本 `mass_kg`；弹道系数 `β=m/(Cd·S_ref)` 用当前参考面积。这些派生值仅用于显示与自动化校验，不回写游戏或 CSV。
- 会话极值（MAX MACH/MAX Q/MAX LOAD/PEAK HEAT/PEAK TEMP/MAX STRESS）与告警跳转按当前已加载样本的逐行峰值索引定位（同时刻并列取先出现者），跳转后进入 `PAUSED` 历史查看；拖动时间轴或继续实时不会修改统计。遥测阶段带/事件标记只在联动遥测命中时绘制，缺失时不影响气动曲线。
- 图表悬停与点击只在当前可见时间窗口（窗口以游标结尾）的样本中取最近者，不做时间/像素插值；极线图按样本点在屏幕上的欧氏距离取最近者。点击时间序列图后游标移到该样本，窗口随之以新游标结尾并重排坐标。`--hover`/`--click` 探针使用客户区像素坐标且依赖当前 `--size` 布局（默认 1360×900 下 TELEMETRY 四个 plot 与 PARTS 行位置固定），用于自动化与回归，不模拟真实鼠标按下/释放序列、拖拽或弹出菜单（探针点击忽略 `open`/`session`）。
- 会话告警轨迹由已加载样本逐行按与告警胶囊相同的阈值统计（warning/critical 取该样本最严重级别）；`first_alarm_time_s`/`last_alarm_time_s` 相对会话首样本。`[`/`]` 在已加载告警样本间前后跳转且不循环；时间轴告警刻痕按像素去重（严重告警优先显示），不单独持久化告警历史。
- 热/结构告警阈值：临界温度比 ≥ 0.8 警告、≥ 0.95 红/≥ 1.0 超温；`chute_too_hot` 红色；接头利用率 ≥ 0.75 警告、≥ 1.0 红色；受损接头数 > 0 警告（同时过载时红色）。这些是监测提示，不改变游戏逻辑。
- 遥测联动只做最近邻时间匹配（`|Δt| ≤ 0.30 s`），不插值；遥测文件按 GUID 文本快筛 + 至多 8 个匹配分段，极长会话轮转超过 8 段时只保留前 8 个匹配文件；无匹配时遥测字段显示 `no match`。
- 同一时刻只显示一个会话；会话切换会清空当前窗口内历史，不回写游戏或记录文件。
- 窗口按 100% 像素绘制，不随系统 DPI 缩放；最小外部窗口 1140×820 时自动压缩右栏与图例，PARTS 系统面板底部内容在最小高度下可能裁剪（默认 1360×900 完整显示）。

## F-35A 部件几何与第 89 列（2026-12-30）

- 主 CSV 第 89 列 ircraft_components：
ame:fx:fy:fz:px:py:pz:cl，以 | 分隔；仅在分布式机体气动（如 F-35A）有载荷时写入。力为机体系 N，作用点为机体系 m。
- parts.csv 追加三列 parent_name,component_kind,component_index；35a 部件行之后追加 17 行部件几何（lags=32，父名 35a，component_kind: 0 机身、1 进气道、2 LERX、3 机翼、4 平尾、5 垂尾、6 喷口）。旧的 19 列 parts.csv 仍兼容。
- AeroMonitor 读取部件行后隐藏父级粗盒，按真实布局绘制 2D/3D 机体；部件温度/载荷颜色通过 parent_name 映射到父部件遥测状态；LOAD HEAT 视图为每个部件画载荷箭头并标注最大三个部件。


## 2026-12-31 更新：内存、飞机摆正与分凸包受力

- **内存**：CSV 与遥测文件改为 64 KiB 流式读取，只保留未完成行缓冲；遥测按第三列 `vessel_guid` 原地过滤当前飞行器并限制为 12000 样本 / 2000 事件；重复的 `part_ids`、`part_limits_k`、部件名按值复用。12000 行回放裁剪后 `rows=8181`、Working Set 56.1 MB；真实 37 MB F-35A 日志回放 Working Set 66.7 MB。
- **F-35A 摆正**：`.parts.csv` 含组件行时判定 `IsAircraft`，显示系采用 `D(x,y,z)=(z,-y,x)`，把 +X 上 / +Z 机头的部件摆成水平且机头朝 +X；2D 侧视同样使用 +X 向上并修正阻力/升力箭头符号。
- **分凸包/分部件受力**：FLOW 新增 **COMP LOADS** 颜色模式（`--color comp` 或 FLOW 下按 `C`）。2D/3D 在每个气动分部件（F-35A 共 17 个，覆盖 15 个碰撞凸包对应区域）的气动中心绘制真实力箭头、按自身载荷着色，3D 右下角列出前 8 名载荷；snapshot JSON 新增 `aircraft_components` 数组。游戏控制台 `cosm.Vessel.DrawAero 2` 同步绘制逐部件箭头与标签。
- **F-35A 矢量喷口**：`GimbalRangeDeg=20`、`GimbalRateDegPerSec=60`，推力作用于喷口枢轴 `NozzlePivotM=(0,0,-6.95)`（相对湿质心臂长约 6.215 m）；飞机操纵轴映射为 X=偏航/Y=俯仰/Z=滚转，地面 45–70 m/s 门限内不矢量偏转，整机网格不随喷口旋转。
- 详细验证见 [AERO_MONITOR_AND_F35A_VECTORING_2026-12-31](../Verification/AERO_MONITOR_AND_F35A_VECTORING_2026-12-31.md)。
