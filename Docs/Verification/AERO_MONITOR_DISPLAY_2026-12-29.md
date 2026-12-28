# Aero Monitor 显示内容优化第一批（P0）——实现与验证（2026-12-29）

在 `main`（基线 `6a5ac77`）的 `Tools/AeroMonitor/` 上完成显示内容优化第一批（P0）。本轮**只改外部监测程序与文档**：不改存档格式、`Config/CosmSystem.json`、记录器 CSV 格式、气动常量、游戏逻辑或遥测格式；快照 JSON 仅新增字段，既有字段保持不变。

## 1. 实现内容

### 1.1 蒙皮 / 热芯双温度与部件详情卡
- `PARTS` 逐件表 `TEMP K` 列改为双行：首行蒙皮温度 `part_temps_k` + 占限值百分比 + 温度条，次行热芯温度 `part_core_k`（`core xxx K`，高于蒙皮 5 K 显示 `▲`，`core —` 表示无热芯/旧数据）。
- 2D/3D/PARTS 联动 hover/钉选部件，叠加 `PART DETAIL` 卡片：名称、级段、形状/flags/尺寸、蒙皮与热芯温度/限值/百分比、质量/燃料/烧蚀、力矢量（箭体系）、作用点 `part_points_m`、力臂 `part_points_m − com`、逐件力矩 `r×F`（My 与三分量）。
- 2D/3D 部件命中按面片投影（2D 为逐件矩形，3D 为面片多边形），hover 虚线高亮、钉选薄荷绿实线高亮；`ESC` 或点击空白清除；点击 hover 卡片可钉选该部件。`--select <part_id>` 用于启动/快照时钉选（未知 ID 不解析为 `selected_part`）。

### 1.2 逐件力矩与作用点
- `PARTS` 表新增 `MOMENT My` 列（次行 `|M|`，正值 Amber / 负值 Blue）与排序按钮 `SORT: LOAD / TEMP / MOMENT / ORDER`（`MOMENT` 按 `|r×F|` 降序，并列按力模长）。
- 力矩与力臂使用 `.parts.csv` 的 `com_*`（缺失时使用示意 COM 并在界面标注 `schematic`）；在源数据缺少逐件数组时不计算、不显示伪造力矩。

### 1.3 CP−COM 稳定性与派生指标
- 2D/3D 视图中 CP 与 COM 之间绘制虚线并标注 `CP−COM ±x.xx D`（`Δz/D = (COM.z−CP.z)/D_ref`，正值表示 CP 在 COM 之后/稳定方向；`Drag+Lift > 0.5 N` 且 CP 非零时显示）。
- 右栏 `AERO FORCES` 在高度压缩后新增 `DERIVED`（`L/D = LiftN/DragN`、`CdA = Cd·S_ref`、`g = LoadN/(m·g0)`、`T/W = ThrustN/(m·g0)`，`g0 = 9.80665`）、`STAB`（`CP z`、`COM z`、`Δz (D)`、`Δr (m)`，Δz 负值琥珀色）、`REF`（`S`、`D`、弹道系数 `β = m/(Cd·S_ref)` t/m²）。
- 顶栏指标卡副行同步：AERO LOAD 追加过载 `g`，Cd 卡改为 `L/D + CdA`。

### 1.4 遥测阶段带与事件标注
- 底部时间轴按联动遥测 `guidance_kind` 绘制阶段色带（ASCENT 蓝、LANDING 琥珀、RENDEZVOUS 紫、AUTO TRANSFER 薄荷绿、SCRIPT 灰、NODE BURN 粉），标题追加当前 `GUIDANCE/Phase`。
- `MACH` / `DYN PRESS` / `AoA-SLIP` 曲线内按联动遥测事件时间绘制竖虚线 + 顶部菱形（警告粉、普通青绿）；`POLAR` 与气动视图不变。

### 1.5 告警胶囊与会话极值跳转
- 顶栏告警胶囊注册点击命中：跳到最严重告警样本（先比严重级别，同级取 `CriticalRatio + JointUtilization + (CHUTE HOT ? 4 : 0) + (受损接头 ? 4 : 0)` 最高者），跳转后进入 `PAUSED`。
- `SESSION` 面板改为 6 行可点击极值：`MAX MACH`、`MAX Q`、`MAX LOAD`（含 g）、`PEAK HEAT`、`PEAK TEMP`、`MAX STRESS`，均带 `T+` 时刻；hover 高亮、点击跳到对应样本，无数据行不注册跳转。行数、跳过行数、时长、采样率、限幅行数合并到 meta 行。
- `ResetStats/UpdateStats` 同时追踪 6 类峰值的索引；快照 `stats` 导出对应 `*_time_s`（及热流峰值高度）。

### 1.6 快照 JSON 扩展（仅新增）
- `geometry.com_m`。
- `stats`：`max_mach_time_s`、`max_q_time_s`、`max_load_time_s`、`max_heat_flux_time_s`、`max_heat_flux_alt_m`、`max_critical_k_time_s`、`max_hottest_shield_k_time_s`、`max_joint_utilization_time_s`。
- `derived`：`ld_ratio`、`cda_m2`、`ballistic_coeff_kg_m2`、`load_g`、`decel_g`、`tw_ratio`、`has_cp_offset`、`cp_com_dz_m`、`cp_com_dr_m`、`cp_com_margin_d`、`cp_com_stable`。
- `parts[i]`：`arm_m`、`moment_nm`、`moment_y_nm`。
- 顶层 `selected_part`（未选中为 `null`）：`part_id/stage/flags/dims_m/sample_index/temp_k/core_k/limit_k/ablated_kg/mass_kg/fuel_kg/force_mag_n/force_n/point_m/arm_m/moment_nm/moment_y_nm`。

### 1.7 细节修正
- `FmtSigned` 统一处理符号：修复 `"+0.00;-0.00"` 格式下出现 `++0.00` 以及微小负数四舍五入为 `-0.00` 的显示问题。
- 最小窗口宽度（1140×820）：逐件表标题与列名按可用宽度缩短（`PARTS / 逐件载荷`、`FORCE kN`、`My kN·m`、`MASS`），避免省略号截断。
- 部件详情卡：未钉选的 hover 卡不再遮挡光标下方的命中判定（避免卡片盖住目标时 hover 反复开关）；钉选后卡片吞掉点击。

## 2. 自动化与视觉验证

| 项目 | 结果 | 证据 |
| --- | --- | --- |
| `Tools/AeroMonitor/Start.cmd --build` | **成功**（退出码 0） | 编译到 `Saved/Tools/CosmAeroMonitor.exe` |
| `Tools/AeroMonitor/Test.ps1` | **通过** | 目录 `Saved/Tools/TestAero-8aed6e2ebae14ebba3ea5896b47a19d7`；输出 `... per-part loads, telemetry link and legacy compatibility passed.` |
| 视觉检查（1360×900 / 1140×820 快照） | **通过** | 同目录 `ext/flow_selected.png`、`ext/parts.png`、`ext/parts_selected.png`、`ext/parts_small.png`、`geom/flow.png`、`geom/telemetry.png`、`legacy/legacy_parts.png`、`vis/telemetry.png` |

### 2.1 自动化断言（`Test.ps1` 新增 ⑤b 及峰值时刻断言）

fixture（`ext` 会话，`cursor=0.1`，3 部件 `nose_cone/tank_l/fin_basic`，`.parts.csv` COM `(0,0,1.0)`，CP `(-0.1,0,6.5)`，D=3.75，S=11.0，质量 143384 kg）：

- 峰值时刻：`max_heat_flux_time_s=0.0`、`max_critical_k_time_s=0.1`、`max_joint_utilization_time_s=0.1`。
- 派生指标：`ld_ratio=0.075`（30 kN / 400 kN）、`cda_m2=12.1396`（1.1036×11.0）、`load_g=500000/(143384×9.80665)`、`decel_g=400000/(143384×9.80665)`、`tw_ratio=2400000/(143384×9.80665)`、`ballistic_coeff_kg_m2=143384/12.1396`。
- CP–COM：`geometry.com_m[2]=1.0`、`derived.has_cp_offset=true`、`cp_com_dz_m=-5.5`、`cp_com_margin_d=-5.5/3.75`、`cp_com_dr_m=0.1`、`cp_com_stable=false`。
- 逐件力矩：`nose_cone` 力臂 z=0、My=0；`tank_l` `moment_nm[0]=-500`、作用点 (0,0,2)→力臂 (0,0,1)；`fin_basic` 力臂 z=-2.5、`moment_nm=(0,-6250,0)`、`moment_y_nm=-6250`。
- `selected_part`：无 `--select` 时为 `null`；`--select tank_l --view parts` 得 `temp_k=410.5`、`core_k=400.5`、`limit_k=1500`、`moment_nm[0]=-500`、`arm_m[2]=1.0`；`--select fin_basic --view flow --color load` 得 `flags=8`、`dims_m[0]=0.15`、`force_n[0]=2500`、`moment_y_nm=-6250`；`--view parts --size 1140x820 --select fin_basic` 快照正常生成（约 116 KB PNG）。
- 未回归：实时轮换/尾读/坏行恢复/回放/旧 35 列 CSV（PARTS 显示不可用提示、无伪造逐件/告警/姿态）、几何旁文件、遥测联动、热/结构层与现有全部 JSON 字段。

### 2.2 视觉检查要点
- FLOW 选中 `fin_basic`：2D 尾翼与 3D 尾翼面薄荷绿高亮，卡片显示 `PINNED`、`SKIN 350 K/1500 K 23%`、`CORE — no core`、`MOMENT My -6.25 kN·m · |M| 6.25 kN·m`、`x +0.00 y -6.25 z +0.00 kN·m (r × F about COM)`；2D/3D 均标注 `CP−COM -1.47 D`；右栏 `DERIVED L/D +0.08 · CdA 12.14 m² · g 0.36 · T/W 1.71`、`STAB CP z +6.50 · COM z +1.00 · Δz -1.47 D · Δr 0.10 m`、`REF S 11 m² · D 3.75 m · β 11.8 t/m²`。
- PARTS 1360×900：4 个排序按钮完整；行显示蒙皮/热芯两行、My/|M|、质量/燃料/烧蚀；6 个峰值行带时刻且完整显示；右侧卡片无重叠。
- PARTS 1140×820 + `--select fin_basic`：表头缩短为 `FORCE kN / My kN·m / MASS`，卡片与 6 个峰值行仍完整显示。
- 带联动遥测的 `vis/telemetry.png`：Mach/q/AoA 图内左缘出现事件虚线+菱形，时间轴 0–0.2 s 出现 ASCENT 蓝色阶段带，标题追加 `ASCENT/GravityTurn`。

## 3. 限制与说明

- 本轮未改动游戏端/记录器代码，未重跑 UE 编辑器全量与玩法测试；验证范围为 Aero Monitor 外部程序构建、`Test.ps1` 自动化（含快照 PNG/JSON 像素级生成与字段断言）和生成图像人工检查。
- 逐件力矩 `r×F`、CP−COM 裕度、`L/D`、弹道系数均为显示层基于当前样本/几何的派生值，不是刚体动力学或 CFD 结果；`L/D` 使用 `LiftN/DragN`，配平/配平升力仍未建模；示意几何下的 COM/CP 不作静稳定结论。
- 遥测阶段带/事件线依赖 `--telemetry-dir` 命中的联动遥测文件；无匹配时仅显示气动数据。
- 快照 JSON 不保证保留两位小数（沿用原始 double 精度）；界面显示按各自格式取整。

复跑命令：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\AeroMonitor\Test.ps1

# 生成选中部件 / 遥测曲线快照
.\Saved\Tools\CosmAeroMonitor.exe --file "<csv>" --telemetry-dir "<telemetry-dir>" --view parts --cursor 0.1 --select tank_l --snapshot "<out>\parts.png" --timeout 10
.\Saved\Tools\CosmAeroMonitor.exe --file "<csv>" --telemetry-dir "<telemetry-dir>" --view telemetry --cursor 0.1 --snapshot "<out>\telemetry.png" --timeout 10
```
