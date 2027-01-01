# F/A-18D 真实几何气动与可动部件联动优化（2026-12-31）

> 目标：把此前为布局/载荷分摊而设的 38 个**轴对齐代理盒**升级为由源模型实测得到的**真实几何气动分区**，让分布式气动求解器使用真实后掠/外倾局部坐标系；同时让可动翼面（副翼、襟翼、缝翼、平尾、方向舵、减速板等）在滚转、抬头、减速等操作中由飞控/调度真实驱动并可见。

- 几何来源：`Art/CF25R/fa18d/FA18D_source.blend` 导出的 `work/fa18d_detailed.npz/.json` 与 21 个碰撞凸包 `fa18d_collision_hulls.json`。
- 新增/修改：`Tools/PartStudio/extract_fa18d_aero_geometry.py`、`generate_fa18d_airframe_table.py`、`Art/CF25R/fa18d/fa18d_aero_components.json`、`CosmFA18DAirframe.inl`、`CosmVesselTypes.h`、`CosmVesselAero.cpp`、`CosmVesselPartCatalog.cpp`、`CosmFA18DSystems.cpp`、`CosmFA18DVisuals.cpp`、`CosmVesselActor.h`、`CosmFA18DAircraftTest.cpp`、`CosmFA18DGameplayTest.cpp`、`Tools/AeroCfd/fa18d_su2/`（Python 镜像、网格/后处理脚本与真实几何 SU2 复跑）。
- 既有 F-35A 路径不变：`FCosmAirframeComponent::bOrientedAero` 默认 `false`，F-35A 仍走原 `CenterM`/全局流公式；只有 `fa18d` 的 14 个升力面启用真实局部坐标系。

## 0. 优化前后关键结果

| 项目 | 优化前（代理盒） | 优化后（真实几何） |
|---|---|---|
| 气动分区几何 | 38 个轴对齐 AABB，`Orientation=Identity` | 38 个真实源网格/凸包导出的 OBB：`CenterM`/`SizeM`/`Orientation`；外部 28 盒平均落在 21 凸包内 **59.2% → 72.4%**（全部 38 盒 66.6% → 75.9%） |
| 升力面局部流 | 全局机体 X/Z 平面，忽略后掠/外倾 | 14 个升力面（4 翼、2 襟翼、2 副翼、4 缝翼、2 平尾）使用实测后掠/外倾局部坐标系求局部迎角与升力方向；方向舵/垂尾等 18 个部件带真实非单位朝向 |
| 升力线斜率 `CLa(M0.8)` | 3.91/rad | **3.84/rad**（测试区间 3.2–4.3） |
| 静稳定裕度 M0.3/0.8/1.6 | 0.0818 / 0.0841 / 0.0604 MAC | **0.1296 / 0.1318 / 0.1092 MAC**（仍稳定，测试区间 0.03–0.28） |
| AeroLab 5 km M0.8 AoA 6° | Cl 0.4210, Cd 0.0463, Cm −0.0305, pitch margin 0.1391 MAC | **Cl 0.4125, Cd 0.0466, Cm −0.0510, pitch margin 0.1958 MAC**；clean ClMax 1.612 → **1.517**（仍在 1.45–1.75） |
| 11 km 平飞配平 M0.8 | AoA 5.71°, stab −2.02°, CL 0.379, L/D 8.49 | **AoA 5.83°, stab −3.48°, CL 0.365, CD 0.0454, L/D 8.03** |
| 11 km 平飞配平 M1.6 / M2.0 | L/D 2.44 / 2.06，D 62.3 / 77.5 kN | **L/D 2.34 / 1.97，D 62.5 / 77.8 kN**；推力 65.5 kN > 62.5，41.5 kN < 77.8（M1.6 可维持、M2.0 不可维持，包线不变） |
| 真实几何 SU2 31 例（M0.8 5.71° 干净） | CL 0.4766, CD 0.3072, CMy +0.0860, 静稳定裕度 −0.299 MAC | **CL 0.5553, CD 0.3540, CMy −0.0360, 静稳定裕度 −0.022 MAC**；CMy 符号与模型一致，静稳定度由 −0.299 提升到接近中性 |
| 可动翼面联动 | 副翼/平尾随杆量，襟翼/缝翼仅手动/部分调度 | 新增 ARI 协调方向舵（滚转时方向舵 2.0° 同向偏转）、AUTO 自动襟翼/缝翼随速度/AoA 调度、可见通道实测与自动化断言 |

> 阻力仍是盒体 Euler 的主要偏差（M0.8 巡航 SU2 CD 0.354 vs 模型 0.0448，约 7.9 倍）：OBB 仍是有钝边的方形壁面，不是翼型表面网格。**保持模型系数不变（仅把 `LiftSlopePerRad` 3.3→3.38 补偿局部后掠流）** 是正确选择。

## 1. 真实几何提取

`python Tools/PartStudio/extract_fa18d_aero_geometry.py` 生成 `Art/CF25R/fa18d/fa18d_aero_components.json`（schema `cosmfoundry.fa18d_aero_components` v2，38 项，L/R 镜像误差 0.0 m）：

- **点集**：
  - 机身四段：真实外模线/蒙皮/座舱盖/尾锥等源网格点按站位（z ≥ 5.45 / 1.20–5.45 / −2.80–1.20 / < −2.80 m）切分；
  - 进气道/LEX/喷口：对应碰撞凸包顶点集（由同一源模型分组得到）；
  - 机翼内/外、襟翼、副翼、缝翼内/外、平尾、垂尾、方向舵：源模型对应对象（`Wing.Inner/Outer`、`Flap`、`Aileron`、`LE.Inner/Outer`、`Stabilator`、`Fin`、`Rudder` 及其 Hardware/Bracket/Tongue 子件）；
  - 7 个挂架、减速板 `Brake.Dorsal`、起落架（10/11/17 集合的支柱/机轮/舱门/撑杆等实际展开网格）、着舰钩 `Hook`。
- **朝向**：水平升力面用真实弦中点随展向斜率拟合后掠角，构造 `X=法向、Y=展向、Z=弦向` 右手正交系；垂尾/方向舵用 20° 外倾 + 实测后掠；机身/进气道等按机体轴。
- **几何中心/尺寸**：实际点集在局部系内的 OBB 中心与三向尺寸。
- **气动作用点 `AeroCenterM`**：
  - 升力面（翼、襟翼、副翼、缝翼、平尾、LEX、垂尾、方向舵）保留标定后的气动中心（确保静稳定度/配平/包线不在无风洞数据的情况下漂移）；
  - 机身、进气道、喷口、挂架、减速板、起落架、着舰钩使用真实几何中心（阻力作用点由真实外形决定）。
- 例：`WingInnerR` 真实 OBB 中心 `(-0.103, 2.397, -2.439)`、尺寸 `(0.342, 3.170, 2.048)`、后掠四元数 `(-0.1151, 0, 0, 0.9934)`（约 13.2° 后掠）；`StabilatorR` 尺寸 `(0.527, 3.681, 2.232)`、四元数 `(-0.2901, 0, 0, 0.9570)`（约 33.7° 后掠）；`VerticalTailR` 四元数 `(-0.2547, 0.1784, -0.5451, 0.7785)`（20° 外倾+后掠）；`FuselageNose` 尺寸从旧盒 `(1.05,1.35,3.05)` 改为真实 `(1.414,1.276,3.083)`。

`generate_fa18d_airframe_table.py` 现输出 16 字段种子：`Name, Kind, CenterM, AeroCenterM, SizeM, Orientation, AreaM2, SideAreaM2, DragAreaM2, WaveDragAreaM2, VortexLiftCoeff, ControlEffectiveness, bFoldDependent, bGearDependent, bHookDependent, bOrientedAero`。`FCosmAirframeComponent` 新增 `AeroCenterM` 与 `bOrientedAero`；`F35A` 的 `AddComp` 设置 `AeroCenterM=Center` 并保持 `bOrientedAero=false`。

### 1.1 几何一致性（优化后）

![优化后的几何三层叠加](real_aero/FA18D_GEOMETRY_STACK.png)

- 38 个真实 OBB 中 **18 个**带非单位朝向（14 个启用局部流的升力面 + 2 垂尾 + 2 方向舵）；外部 28 盒平均 72.4% 采样体积落在 21 个碰撞凸包内（旧 AABB 59.2%），挂架 94.8%，虚拟 3 盒 64.5%；外部盒 OBB 并集包围盒 4.306 × 11.681 × 17.487 m（旧 3.125 × 11.130 × 16.875 m），略大于源模型 4.660 × 11.430 × 17.067 m 是因为 OBB 角点较保守，属正常。
- 完整图与数据：`Docs/Verification/real_aero/FA18D_GEOMETRY_STACK.png`、`FA18D_GEOMETRY_3D.png`、`FA18D_MODEL_CONSISTENCY.png`、`geometry_consistency.json`。
- 旧代理盒基线图仍保留在 `Docs/Verification/FA18D_GEOMETRY_*.png` 与 [FA18D_GEOMETRY_AND_SU2_2026-12-31.md](FA18D_GEOMETRY_AND_SU2_2026-12-31.md)（优化前快照）。

## 2. 气动求解器升级（F/A-18D 专用真实局部坐标系）

`AircraftComponentForce` 对 `C.bOrientedAero == true` 的部件：

1. `R = C.Orientation`，先把局部来流 `Dl` 变换到部件局部系 `DlLoc = R^T Dl`；`Dp2i = DlLoc.X² + DlLoc.Z²`，`Alphai = atan2(-DlLoc.X, DlLoc.Z)`；
2. 局部升力方向 `(cos α, 0, sin α)` 经 `R` 旋回机体轴后乘 `Q·Dp2i·Area·CL`；阻力仍沿机体局部速度 `Dl`；
3. 平尾同理：局部迎角 `AlphaT` 与偏转 `DeflRad` 在局部系合成升力角，再把升力方向旋回机体轴；
4. 诱导阻力、失速/分离、襟副翼/缝翼增升、激波阻力、折叠/起落架/着舰钩逻辑保持原公式；每个部件力仍绕 `C.AeroCenterM` 取矩；
5. `LiftSlopePerRad = 3.38`（原 3.3）：真实后掠框架使 `Dp2≈cos²(sweep)`、有效迎角略降，需要约 +2.4% 斜率补偿以维持原有 `CL(6°)` 与 ClMax 标定。

效果（编辑器自动化实测日志 `Saved/Logs/Tests-20261231-200402.log`）：

- `CLa(M0.8) 3.84/rad`、`M1.6 2.61/rad (68%)`；
- 静稳定裕度 M0.3/0.8/1.6 = **0.1296 / 0.1318 / 0.1092 MAC**（真实几何 + 后掠局部流下仍保留 11–13% 稳定裕度）；
- 11 km 平飞配平：M0.8 AoA 5.83°、平尾 −3.48°、CL 0.365、CD 0.0454、L/D 8.03；M1.6 AoA 2.17°、平尾 −0.45°、CL 0.097、CD 0.0415、L/D 2.34、D 62.5 kN；M2.0 L/D 1.97、D 77.8 kN；满加力 M1.6 65.5 kN > 62.5 kN，M2.0 41.5 kN < 77.8 kN；
- 高速/跨声速：M0.3/M1.05/M1.6 CD = 0.0269 / 0.0574 / 0.0411；零升 CD 0.02521；M1.05 峰仍 > 1.7× 亚声速；
- 增升：M0.3 α=12° 干净 → 襟翼 30°/缝翼 19° CL 0.804 → 0.887，阻力增加 >8%；减速板 54° 增加 18.71 kN 阻力、俯仰力矩 −93,704 → −80,419 N·m；起落架/着舰钩增阻、折叠翼、LEX、12 g 均通过原断言。

## 3. 可动翼面在滚转/抬头/减速中的真实联动

先回答“可动机翼和副翼等能否真实运动”：

- **飞行中会动的“机翼”部件**：副翼（左右独立）、襟翼（左右）、前缘缝翼（内外各左右）、平尾（左右全动，可差动）、方向舵（左右独立）、减速板。它们各自的独立网格由 `CosmFA18DVisuals.cpp` 按 `AircraftControl` 通道逐帧写入相对旋转，和外翼折叠（仅停机允许）不同。
- **外翼折叠**（`Wing.Outer.L/R`）按真实联锁只在停机、油门怠速时展开/折叠；空中被拒绝（`Y` 提示 inhibited），不会在滚转中折翼。飞行中机翼变形实际表现为副翼/襟翼/缝翼的偏转与吹风。
- 本轮新增/强化的联动：
  1. **滚转**：`A`/`D` → 副翼差动（±21°，含 HALF/FULL 下垂 15°/24°） + 平尾差动（±8°） + **新增 ARI 协调方向舵**（`PilotRoll·0.12` 与滚转同向，满杆约 2°）；自动驾驶/阻尼力矩残差仍由反作用轮补足。
  2. **抬头**：方向键上 → 两片平尾 TE-up（最大 −24°），差动混合参与滚转；高 AoA 时缝翼自动伸出（AUTO/HALF/FULL 均按 `AoADeg` 调度到最多 19°）。
  3. **减速**：`J` → 减速板 54°（1.8 s，面板+撑杆+作动杆 3 个网格联动，阻力 +18.7 kN）；`F` 切 HALF/FULL 在 250→135 kn 内随速度自动放襟翼 30°/39°、副翼下垂 15°/24°、缝翼 10°–19°；**AUTO 模式现在也按速度/AoA 自动放襟翼（最高 39°）、副翼下垂（15°）与缝翼（12–19°）**，250 kn 以上或 Mach>1.2 收上，地面收上。
  4. **可见性自动化证据**：新增 `AVessel::GetAircraftVisualSurfaceValue("aileron_l" 等描述符 id)` 返回实际写入视觉网格的最后通道值。

实测（`Saved/Logs/GameplayTests-20261231-200549.log`，最终构建）：

```text
111/111 components
parked @4.2s: canopy 1.00 hook 1.00 fold 0.60 flap 39.0 slat 12.0
  → 视觉网格: wing_outer_l/r 0.60, flap_l/r 39.0°, le_outer_l/r 12.0°  (断言通过)
brake/hook @5.5s: brake 46.5 deg (→54°), hook 1.00, drag 28.6 kN
  → 视觉网格: brake_dorsal 46.5°, hook 1.00  (断言通过)
surfaces @5.85s: stab L/R -10.4/-20.8, aileron L/R 13.7/-13.7, rudder L/R 2.0/2.0
  → 视觉网格: aileron 13.7/-13.7, stabilator -10.4/-20.8, rudder 2.0/2.0, flap 0/0  (断言通过)
gear down @10.1s: pos 1.000, doors 0.00; brake_dorsal ≈ 0, hook ≈ 0  (断言通过)
takeoff: rotate 70.1 m/s, liftoff 103.1 m/s, max pitch 17.6°, fuel 4748 kg
```

- 驻机阶段同时验证了折叠翼/襟翼/缝翼/减速板收回后的可见网格值；飞行阶段验证了 J/H 部署时面板与钩的可见值、滚转+抬头时副翼/平尾/协调方向舵的可见值（视觉通道与飞控指令逐位一致）。
- 限制：ARI 增益 0.12 与 AUTO 调度曲线为工程近似，不是完整 NATOPS FCS 控制律；未做渲染窗口截图验收，视觉正确性由实际通道值与同一更新函数驱动。

## 4. 真实几何 SU2 复跑（31 例）

使用新表与真实 OBB 重新生成网格（半模细网格 53,144 四面体 / 13,335 节点；旧 51,601/12,791），31 例全部 `exit=0`（500 步，累计 SU2 379.2 s；末 10% 极差 CL ≤ 3.2e-4、CD ≤ 1.3e-3）。结果保存在 `Tools/AeroCfd/fa18d_su2/results_real/`，图在 `Docs/Verification/real_aero/`（旧 `results/` 与旧图保持为优化前基线）。

![真实几何 SU2 整机攻角扫描](real_aero/FA18D_SU2_full_sweeps.png)

| M | AoA° | CL SU2 | CL 模型 | CD SU2 | CD 模型 | CMy SU2 | Cm 模型 |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.8 | −2 | −0.0246 | −0.1325 | 0.2835 | 0.0304 | −0.0496 | +0.0400 |
| 0.8 | 0 | 0.1270 | 0 | 0.2844 | 0.0287 | −0.0441 | +0.0124 |
| 0.8 | 2 | 0.2791 | 0.1352 | 0.2973 | 0.0305 | −0.0415 | −0.0124 |
| 0.8 | 5.71 | 0.5553 | 0.3921 | 0.3540 | 0.0448 | −0.0360 | −0.0487 |
| 0.8 | 8 | 0.7203 | 0.5539 | 0.4090 | 0.0620 | −0.0323 | −0.0637 |
| 0.3 | −2 | −0.0893 | −0.1262 | 0.3900 | 0.0268 | −0.1071 | +0.0386 |
| 0.3 | 0 | 0.1032 | 0 | 0.3920 | 0.0252 | −0.0920 | +0.0122 |
| 0.3 | 2 | 0.2967 | 0.1289 | 0.4092 | 0.0269 | −0.0783 | −0.0114 |
| 0.3 | 5.71 | 0.6468 | 0.3743 | 0.4771 | 0.0401 | −0.0491 | −0.0456 |
| 0.3 | 8 | 0.8579 | 0.5290 | 0.5414 | 0.0560 | −0.0285 | −0.0595 |

- 升力线斜率 M0.8：SU2 **4.272/rad** vs 模型 **3.937/rad（+8.5%）**（旧 +10.9%）；M0.3：**5.430 vs 3.758/rad（+44.5%）**（旧 +62.4%）。
- 静稳定裕度（拟合）：M0.8 **−0.022 MAC**（旧 −0.299）、M0.3 **−0.082 MAC**（旧 −0.281）；模型 +0.151/+0.149（1° 探针 +0.1318/+0.1296）。CMy 在全部攻角下已与模型同号（低头）。
- 网格收敛（M0.8 AoA 5.71，半模 ×2）：粗 18,002 tets → 细 53,144 tets：CL 0.5838 → 0.5553（−4.9%）、CD 0.3432 → 0.3540（+3.1%）、CMy −0.0527 → −0.0360（旧版分别 −11%/+10%/+13%）。
- 逐部件（M0.8 5.71°，SU2 vs 模型）：机翼内+外 CL 0.2538 vs 0.2188；平尾 CL 0.0532 vs 0.0520、CMy −0.0855 vs −0.0733；机身四段+喷口+进气道 SU2 CL 0.1918、CMy +0.0602（模型 0）；襟翼/副翼/缝翼盒在真实朝向但彼此仍分离，SU2 CL −0.0264/−0.0141/+0.0856 与模型 +0.0549/+0.0218/+0.0338 仍有明显差距。
- 孤立组：机翼 M0.8 斜率 SU2 1.405 vs 模型 2.195/rad（−36%，旧 −8.4%）；M0.3 1.952 vs 2.092/rad（−6.7%，旧 +40.3%，明显收敛）。平尾 M0.8 AoA 6° CL 0.1319 vs 模型 0.0545（盒体平尾升力仍约 2.4 倍）；垂尾+方向舵 M0.8 AoS 8° CFy 0.1176 vs 模型 0.0925（+27%，旧 0.0931 为 +0.6%），M0.3 0.1933 vs 0.0881（旧 1.6× → 2.2×）。机身组 M0.8 5.71 CL +0.1570 / CMy +0.0495（模型 +0.0110/+0.0135）。

![真实几何 SU2 逐部件载荷](real_aero/FA18D_SU2_components.png)

![真实几何 SU2 孤立部件组](real_aero/FA18D_SU2_isolated_groups.png)

![真实几何 SU2 半模细网格](real_aero/FA18D_SU2_mesh.png)

**结论**：真实朝向/后掠框架显著改善了整机俯仰符号与静稳定度（SU2 由 −0.299 变为 −0.022 MAC，已接近中性；模型稳定裕度由 8% 提高到 13%），升力线斜率偏差下降；但 OBB 仍是方形钝体，Euler 阻力仍远高于标定 Cd0，平尾/垂尾低马赫盒体升力、以及分离的襟翼/副翼盒仍不是真实翼型——因此保留模型系数、仅用 3.38 补偿后掠斜率。若继续提升 CFD 保真度，下一步是把 OBB 壁面替换为真实部件表面/凸包网格并做 RANS。

## 5. 构建、测试与证据

| 检查 | 结果 | 日志/证据 |
|---|---|---|
| 构建（全量 UHT + 205 动作） | **Result: Succeeded**（`ubt_real_aero2.log`，476.01 s） | 最终 DLL/PDB/modules/target 已复制主仓与隔离工程 |

> 说明：首轮构建 `ubt_real_aero1.log` 因 `GetAircraftVisualSurfaceValue` 中误用 `GComponentCount` 失败，已修正为 `GFA18DComponentCount` 后重编成功。

| 检查 | 结果 | 日志 |
|---|---|---|
| 定向编辑器测试 `Part.FA18D` + `AeroLab.FA18D` + `CatalogConsistency` | **PASS 5/5** | `Saved/Logs/Tests-20261231-200402.log` |
| 全量编辑器测试 `CosmFoundry` | **PASS 319/319** | `Saved/Logs/Tests-20261231-200626.log` |
| 玩法 `CosmFoundry.Flight.FA18DSystems`（最终构建，含新增可见通道、ARI、真实几何边界） | **PASS 1/1** | `Saved/Logs/GameplayTests-20261231-200549.log` |
| 玩法回归 `FA18DSystems + F35ALaunch + F35ASupersonicPass + AssemblyLaunch` | **PASS 4/4** | `Saved/Logs/GameplayTests-20261231-200729.log` |
| 真实几何 SU2 31 例 + analyze/make_assets/plot_mesh | **31/31 exit=0**，汇总与图已生成 | `results_real/`、`real_aero/` |
| 既有离线管线 `aero_cfd_pipeline.py validate` | **VALIDATION PASSED**（20 行圆柱横流节点、7 个展弦比 VLM、5 份风洞参考、12 个 SU2 算例、2 个 CFD 可视化数据集） | 本轮末复跑 |

## 6. 已知限制

- `AeroCenterM`（升力面）仍是标定气动中心而非 OBB 中心；这样保留了既有静稳定度/配平/起飞阈值与 319 项测试，但“真实几何中心”与“标定气动中心”分离，记录在类型字段注释和表中。机身/进气道/挂架/虚拟阻力项已切到真实几何中心。
- `LiftSlopePerRad=3.38` 是为真实后掠局部流做的斜率补偿；不同马赫数下斜率变化仍是标定曲线，不是逐 Mach 风洞拟合。
- 真实几何 OBB 仍有方形截面/钝边，SU2 Euler 阻力与分离部件（襟翼/副翼/缝翼）干扰仍不具定量标定价值；舱门/挂架/起落架虚拟阻力未全部进入 SU2 clean 壁面。
- AUTO 模式自动襟翼/缝翼为简化调度（速度 250→135 kn + AoA 8→20°）；ARI 为固定 0.12 比例；高迎角下缝翼/副翼动态失速、抖振、方向舵偏航阻尼协调未建模。
- 未做 RenderedGame 截图/人工窗口验收；可见联动用真实应用通道值 + 编辑器/玩法断言验证，非像素级检查。

## 7. 复现命令

```powershell
# 1) 从源模型/凸包提取真实几何并重生成气动表
python -X utf8 Tools\PartStudio\extract_fa18d_aero_geometry.py
python -X utf8 Tools\PartStudio\generate_fa18d_airframe_table.py

# 2) 几何一致性图（真实几何目录）
$env:FA18D_GEOM_DIR = "Docs\Verification\real_aero"
python -X utf8 Tools\AeroCfd\fa18d_su2\scripts\plot_geometry.py

# 3) 构建 / 测试（隔离工程 fa18dproj；测试前保持双监控）
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -TestFilter "CosmFoundry"
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Flight.FA18DSystems+CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch"

# 4) 真实几何 SU2 复跑（新工作区，不覆盖旧基线结果）
$env:SU2_FA18_WORK = "$env:TEMP\opencode\su2_fa18d_real"
python -X utf8 Tools\AeroCfd\fa18d_su2\scripts\run_batch.py --threads 14
$env:SU2_FA18_CASES = "$env:SU2_FA18_WORK\cases"
$env:FA18D_SU2_RESULTS = "Tools\AeroCfd\fa18d_su2\results_real"
$env:FA18D_SU2_ASSETS = "Docs\Verification\real_aero"
python -X utf8 Tools\AeroCfd\fa18d_su2\scripts\analyze.py
python -X utf8 Tools\AeroCfd\fa18d_su2\scripts\make_assets.py
python -X utf8 Tools\AeroCfd\fa18d_su2\scripts\plot_mesh.py
```

## 8. 可动部件视觉拼装修复（2026-12-31 演示发现）

第一次实际启动游戏演示时，F/A-18D 在跑道上呈“碎裂/缺块”状态。根因定位与修复如下（属优化前资产管线的遗留缺陷，与真实几何气动无关）：

- **根因**：`build_fa18d.py` 导出的 112 个部件 FBX 顶点已经是**部件系（+X 上、+Y 右、+Z 机头）相对各自枢轴的局部坐标**，但 `fa18d_articulation.json`/`CosmFA18DArticulation.inl` 的 `rest_quat_xyzw` 存储的是源对象在父级局部系中的完整姿态（例如 `Wing.Outer.R` 为 −90° 绕 X、襟翼约 ±35°、方向舵/舱门/起落架等也都有非单位旋转）。运行时 `RestQ * Delta` 把已经对齐到部件系的网格**二次旋转**；同时子部件 `RestLoc` 又在父级旋转系下表达，导致外翼、襟翼、副翼、缝翼、方向舵、平尾和舱门等被旋离原位，露出机翼/机身缺口，看起来“碎掉了”。
- **修复**：`CosmFA18DArticulation` 改为**部件系静止约定**：
  - 111 个部件的 `RestQuat` 全部为单位四元数（`{0,0,0,1}`）；
  - `RestLoc` = 子部件枢轴 − 父部件枢轴（部件系，cm），直接与 FBX 局部顶点同系；
  - 旋转轴与平移向量按源对象世界静止姿态 `R0_world` 变换到部件系：`axis_part = R0_world · axis_local`、`trans_part = R0_world · trans_local`，通道/增益/符号保持不变；
  - `Tools/PartStudio/build_fa18d.py` 已同步改为直接生成该约定，`generate_fa18d_articulation_table.py` 重新生成 `CosmFA18DArticulation.inl`（`Art/CF25R/fa18d/fa18d_articulation.json` 已转换；旧文件备份在临时区）。
  - 例：`Wing.Outer.R` 折叠轴变为部件系 `(0,0,−1)`（绕纵轴向上折翼，gain +93）；`Wing.Outer.L` `(0,0,−1)` gain −93；`Aileron.R` 轴约 `(−0.041,0.996,−0.083)`、`Flap.R` `(−0.042,0.993,−0.109)`、`Stabilator.R` `(−0.135,0.991,0)`（展向铰链）、`Rudder.R` `(0.896,0.322,−0.307)`（外倾垂尾铰链）、`Strut.R` `(0,1,0)`。
- **新增回归断言**（`CosmFA18DArticulationTest`）：全部 111 个 `RestQuat` 必须为单位四元数；外翼折叠轴以 Z 为主、方向舵轴以 X 为主、副翼轴以 Y 为主。
- **验证**（修复后）：
  - `ubt_artfix2.log` 增量编译 **Result: Succeeded**（`CosmFA18DVisuals.cpp` + 测试 + 链接，176.8 s）；`ubt_artfix4.log` 重编测试（87.7 s）**Succeeded**；DLL 已复制主仓/隔离工程；
  - 可视包围盒从修复前的 `centre (-0.06,-0.08,0.00) extent 4.78 × 11.47 × 17.07 m` 收紧为 **`centre (-0.04, 0.00, 0.00) extent 4.75 × 11.43 × 17.07 m`**（Y 与源模型 11.430 一致，中心回正）；
  - `Saved/Logs/Tests-20261231-203142.log`：`CosmFoundry.Part.FA18D`（Catalog/Aero/Articulation）**3/3 PASS**；
  - `Saved/Logs/Tests-20261231-204522.log`：全量编辑器 **319/319 PASS**；
  - `Saved/Logs/RenderedGameplayTests-20261231-204039.log`：`-RenderedGame` 下 `FA18DSystems` **1/1 PASS**，并实际输出 1280×720 截图 `Saved/Screenshots/WindowsEditor/FA18D_BrakeHook.png`、`FA18D_Surfaces.png`（该测试世界为黄昏逆光，仅用于过程留档）；日志中 `F/A-18D visible surfaces: aileron 13.7/−13.7°, stabilator −10.4/−20.8°, rudder 2.0/2.0°` 与飞控指令一致；
  - `Saved/Logs/GameplayTests-20261231-204738.log`：`FA18DSystems + F35ALaunch + F35ASupersonicPass + AssemblyLaunch` **4/4 PASS**。
- 说明：测试仍无法替代人眼在 3D 视口逐块确认所有隐藏件（如起落架舱门内侧、折叠铰链）；修复后部件的静止位置已与源部件枢轴/FBX 局部坐标严格同系，外翼、襟翼、副翼、方向舵等不会再出现二次旋转错位。

## 9. 飞行严重摆动修复（2026-12-31 复测发现）

用户在演示中驾驶 F/A-18D 时反馈“飞行时很严重的摆动”。本次用受控玩法自动化（新测试 `CosmFoundry.Flight.FA18DStability`）复现并定位，完成了两项修复。

### 9.1 根因 1：真实几何气动扭矩在载荷账本中丢失“升力平行分量”

- `CosmVesselAero::SolveParts` 计算出的整机气动力矩是正确的（`LastAero.TorqueLocalNm` 的 yaw 分量与 `model_ref.py` 一致），但力的施加方式是把整机气动力折算成一个作用点 `PointM = CgPartM + (F × T)/|F|²`，再在 `ApplyAeroLoads` 中以 `RecordStepForce(..., PointM, F)` 只记录一个**力**。
- 单个作用点上的力只能复现垂直于 F 的力矩分量，**平行于 F 的力矩分量被静默丢弃**：`T_parallel = F·(T·F)/|F|²`。对于机体坐标（+X 上 / +Y 右 / +Z 机头），升力沿 +X，而偏航（风标稳定 / 偏航阻尼）力矩绕 +X——两者平行。因此垂直尾翼/方向舵产生的偏航稳定力矩在手动飞行动力学积分中几乎全部没有进入刚体（只剩很小的非平行部分）。
- 结果：F/A-18D 失去航向静稳定与偏航阻尼，SAS OFF（默认状态）时由小扰动会发展成荷兰滚/滚转-俯仰耦合振荡。受控复现（修复前 `GameplayTests-20261231-213042.log`）：松杆后 8 s 内滚转率最大 **1.333 rad/s**、俯仰率 **0.506 rad/s**、偏航率 **0.624 rad/s**，侧滑最大 **12.70°**，滚转最大 **44.48°**，AoA 波动 0.44–13.0°；同时 SAS OFF 松杆 2 s 后舵面停在上一帧阻尼指令（副翼 1.8/−1.8°、平尾 −0.2/−1.6°），形成常值滚转/俯仰偏置。
- 用离线 6DOF 模型复算：把施加力矩改成 `T - F·(T·F)/|F|²`（点力账本的等效力矩）即可复现同一量级的滚转/侧滑/俯仰振荡；保留完整力矩则自然收敛，确认这是根因而非配平或 SAS 增益问题。

**修复**：
- `CosmVesselAero::SolveParts` 新增可选输出 `OutCouplesNm`（逐部件纯力偶，零件顺序、机体系）。仅对含真实几何朝向升力面（`bOrientedAero`）的机型输出：
  `PartCoupleNm = RotT − (PointM − CgPartM) × RotF`（精确等于被点力漏掉的升力平行力矩分量；F-35A 与旧机型保持原路径与数值不变）。
- `AVessel::ApplyAeroLoads` 记录力之外，把 `PartCoupleNm` 作为纯力偶行写入 `ForceLedger`（`RecordVesselForce(..., 0, CoupleNm)`）；力过载缩放（`AppliedScale`）时同步缩放力偶。Chaos 路径（F/A-18D 不使用）同时把力偶换算为角加速度施加。
- 现在 `ForceLedger.SumAbout(CenterOfMass).TorqueNm` 与 `LastAero.TorqueLocalNm` 在浮点误差内一致，`StepAttitudeControl` 的气动力矩前馈也与实际施加力矩一致。

### 9.2 根因 2（叠加）：SAS OFF 松杆后操纵面冻结在阻尼指令

- `StepAttitudeControl` 在 `SAS OFF + 无杆量 + 2 s 松杆阻尼窗口结束/角速度低于阈值` 时提前 `return`，不再调用 `CommandAircraftPrimaryControls`，导致 `AircraftSys.TargetStab/Aileron/Rudder` 停留在最后一次阻尼输出。
- **修复**：该提前返回分支对 `bAircraftFCS` 机型调用 `CommandAircraftPrimaryControls(ZeroVector, DeltaSeconds, 1.0)` 把目标舵面归零（并清空 `LastAttitudeTorqueLocalNm/LastRateCommandLocalRad`）；SAS ON 与其他载具路径不变。松杆后副翼/平尾/方向舵回中，不再保留常值滚转/俯仰偏置。

### 9.3 修复后验证

| 检查 | 结果 | 日志 / 证据 |
|---|---|---|
| 构建（`CosmVesselAero.h/.cpp`、`CosmVesselActor.cpp`、新增测试；155 动作） | **Result: Succeeded**（480.24 s） | `ubt_couple1.log`（f35build）；DLL/target/modules 已回拷主仓与 `fa18dproj` |
| 定向编辑器 `CosmFoundry.Part.FA18D`（Catalog/Aero/Articulation/**CoupleLedger**） | **PASS 4/4** | `Saved/Logs/Tests-20261231-214555.log` |
| 定向编辑器 `CosmFoundry.AeroLab` | **PASS 7/7** | `Saved/Logs/Tests-20261231-214748.log` |
| 全量编辑器 `CosmFoundry` | **PASS 320/320** | `Saved/Logs/Tests-20261231-214916.log` |
| 玩法回归 `FA18DStability + FA18DSystems + F35ALaunch + F35ASupersonicPass + AssemblyLaunch` | **PASS 5/5** | `Saved/Logs/GameplayTests-20261231-214822.log` |
| `-RenderedGame` 重跑 `FA18DSystems` | 环境 OOM（系统提交内存不足，测试运行阶段崩溃；非断言失败） | `RenderedGameplayTests-20261231-215043.log`、`...215324.log`；视觉代码本轮未改，上一轮 `RenderedGameplayTests-20261231-204039.log` 1/1 PASS |

- **CoupleLedger 断言**（`CosmFA18DCoupleLedgerTest`，`Saved/Logs/Tests-20261231-214555.log`）：在 AoA 4°、β 3°、带角速度状态，整机 `TorqueLocalNm=(−182,791, −191,836, −185,911) Nm`；仅用偏置点力会丢失 **142,826 Nm**，新增纯力偶 `(−141,192, 19,651, 8,820) Nm` 后重组力矩与 `LastAero.TorqueLocalNm` 在 1e-4 相对误差内一致；丢失部分以 +X 偏航力矩为主，验证了根因与修复的针对性。
- **FA18DStability 修复后**（`GameplayTests-20261231-214707.log` / 合并回归 `...214822.log`）：
  - VAB 起飞正常（liftoff 105.3 m/s，爬升到 500 m；SAS STABILITY 4 s 松杆：爬升段最大俯仰率 0.548 rad/s，末段 yaw/pitch/roll 角速度 0/0/0 rad/s，AoA 1.10–1.39°，侧滑 0.02°，滚转 0）。
  - SAS OFF 后 0.35 s 滚转激励 + 8 s 松杆：最大滚转率 0.473 rad/s（激励脉冲本身），**末段（6–8 s）最大角速度 yaw/pitch/roll = 0.025/0.005/0.018 rad/s**，AoA 1.07–1.39°，侧滑最大 **0.82°**（修复前 12.70°），滚转最大 15.56°（修复前 44.48° 且发散），方向舵/副翼/平尾最终偏度 **0.00°**（已回中）。
  - 对比修复前同一测试（`GameplayTests-20261231-213042.log`）的末段最大角速度 0.624/0.527/1.333 rad/s、侧滑 12.70°：严重摆动已消除，SAS OFF 自然稳定性恢复。

### 9.4 复测命令（含新稳定性测试）

```powershell
# 稳定性（单测）
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Flight.FA18DStability"
# 玩法回归
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Flight.FA18DStability+CosmFoundry.Flight.FA18DSystems+CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch"
# 全量编辑器
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -TestFilter "CosmFoundry"
```


## 10. 失速“落叶飘”修复（2026-12-31 复测发现）

用户反馈 F/A-18D 在失速时出现“不可控的落叶飘”。本轮通过离线 6DOF/静力矩分解与新增玩法测试 `CosmFoundry.Flight.FA18DStall` 复现并定位为高迎角气动模型问题，已修复。

### 10.1 根因

- `LERX` 涡升力使用 `Kv * sin²(α) * cos(α)`，在 `|α| < 60°` 全程不衰减；F/A-18D 两个 LERX 的 `Kv=8`、面积 2.601 m²、作用点 `z=+2.05 m`（CG `z=-1.83 m`，力臂 3.88 m）。
- 在 α=25°、襟翼 30°/缝翼 19° 状态，分解静力矩：LERX 单独产生 **+104.6 kNm** 抬头力矩（+26.1 kN 升力），而平尾满偏 TE-down `+20°` 的低头力矩只有 **−79.6 kNm**；净俯仰力矩 `Cm=+0.041` 仍为抬头。α=24° 时满偏低头力矩也仅 `Cm=+0.011`，即 **约 23° 以上即使满杆推杆也无法低头**，飞机进入不可恢复的抬头深失速/翻转；在 α=30–50° `Cm` 持续增大（+0.20→+0.84）。
- 另外原式 `sin²(α)` 对负攻角仍给正升力（非奇函数）；`RollDampingCoeff` 等无法抵消 22–27° 翼面失速过渡带来的滚转阻尼反号；默认 SAS OFF 且没有 FCS 迎角限制器，失速后叠加滚转/偏航扰动即表现为“落叶飘”。
- 对比：关闭 LERX 涡升力后，α=22–50° 在满偏低头平尾下 `Cm` 全程为负（−0.20 → −0.09），说明主因是 LERX 高迎角不破碎且超过平尾恢复能力，而非平尾或气动中心位置错误。

### 10.2 修复

- **真实几何机型（`bOrientedAero`，即 F/A-18D）LERX 涡升力加入高迎角破碎模型**：`|α|≤22°` 保持原值；`22°→34°` 用 smoothstep 衰减到 0；同时把涡升力改为奇函数 `Kv·sin α·|sin α|·cos α·breakdown`，诱导阻力同步乘 `breakdown`。低迎角（4–6°）与既有静稳定裕度/ClMax 标定不变。
- **真实几何机型平尾 CL 上限 0.95→1.05**（`StabCap`），提高高迎角低头恢复余量；F-35A 等旧机型保持 0.95 与旧路径不变。
- 未额外添加人工迎角限制器；失速后松杆可自然低头恢复，满杆推杆也能退出深失速。

### 10.3 修复后验证

- 静态/离线结果（`model_ref.py` 同步更新）：
  - 高升力构型满偏低头（+20°）静俯仰力矩：修复前 25° `Cm=+0.041`、27° `+0.107`、30° `+0.195`、40° `+0.500`；修复后 26° `Cm=−0.013`、30° `−0.086`、36° `−0.156`，中位/满偏均低头。中性平尾在 26–36° 也全程 `Cm<0`。
  - LERX 涡升力 Cl：20° 0.879、30° 0.449（衰减后）、36° 0.000；−16° 为 −0.584（负攻角对称）。
  - AeroLab clean `ClMax 1.523`（不变，阈值 1.45–1.75），`Cl(30°) 1.112`（修复前 1.258，`ClMax−Cl30=0.411>0.15`）；静稳定裕度 M0.3/M0.8/M1.6 = 0.1307/0.1330/0.1098 MAC，与修复前一致。
- **新增玩法测试 `CosmFoundry.Flight.FA18DStall`**（`Saved/Logs/GameplayTests-20261231-224953.log`，1/1 PASS）：
  - 起飞爬升到 825 m，收轮；节流阀收 0，28° 爬升姿态把速度从 275 m/s 减到 112 m/s 后拉杆；AOA 25.2°（105.3 m/s，2880 m AGL）判定进入失速；切 SAS OFF，保持满后杆并按 A 舵 0.35 s 注入横滚不对称。
  - 失速保持 2 s：最大 AoA **50.6°**、最大俯仰 73.9°、最大滚转 **5.7°**、最大侧滑 **4.9°**、最大角速度 yaw/pitch/roll 0.00/0.35/0.44 rad/s——为有界的大迎角下沉摆动，没有出现滚转/偏航发散或落叶飘。
  - 松杆 6 s（SAS OFF）：AoA 降到 **5.8°**、俯仰 −2.0°、速度 60.4 m/s、AGL 3090 m，恢复段最大滚转 6.4°、最大侧滑 6.2°，副翼/方向舵/平尾指令回中（HALF 慢速对称副翼下垂 15° 属高升力构型，不计为滚转指令；舵面差值 0.00°）。
- **测试汇总**：
  - 定向编辑器 `Part.FA18D + Part.F35A + AeroLab.FA18D + AeroLab.F35A`：**11/11 PASS**（`Saved/Logs/Tests-20261231-223935.log`）。
  - 玩法回归 `FA18DStall + FA18DStability + FA18DSystems + F35ALaunch + F35ASupersonicPass + AssemblyLaunch`：**6/6 PASS**（`Saved/Logs/GameplayTests-20261231-225036.log`）。
  - 全量编辑器 `CosmFoundry`：**320/320 PASS**（`Saved/Logs/Tests-20261231-225148.log`）。
  - 增量编译 `ubt_stall_aero2.log` / `ubt_stall_aero7.log`：**Succeeded**；DLL/target 已同步主仓与 `fa18dproj`。
  - 新增编辑器断言（`CosmFA18DAeroTest`）：LERX 20°/30°/36° 与 −16° 涡升力、深失速 26°/30°/36° 中性及满偏低头平尾 `TorqueLocalNm.Y < 0`。

### 10.4 演示崩溃诊断（2026-12-31 22:24，与飞行代码无关）

- 崩溃截图显示 `GenericPlatformMemory.cpp:300 Ran out of memory allocating 0.6 MiB`；对应日志 `Saved/Logs/Launch-demo-20261231-215852.log`：运行约 27 分钟后首先在 `D3D12 CreateCommittedResource` 报 `E_OUTOFMEMORY`（`D3D12Resources.cpp:880`），当时 `LogMemory: Virtual Memory 48531.74 MB used, 41.62 MB free, 48573.37 MB total`，GPU 本地显存仅 `888.64 / 11176 MB` 已用；Windows 报“页面文件太小，无法完成操作”。
- 系统配置 `AutomaticManagedPagefile=False`，页面文件固定 `8–16 GB`，提交上限 47.4 GB；当时系统提交占用已耗尽（同时 WSL 约 3 GB、多个 Firefox 窗口约 5 GB 提交等，另有 3 个 2026-12-30 遗留的 SU2 `build_mesh.py/diag_field.py` Python 进程各占约 1 GB 提交）。
- **结论**：这是主机提交内存/页面文件不足导致的渲染资源与常规分配失败，不是 F/A-18D 气动或本轮代码引起。建议启用系统自动管理页面文件或增大页面文件（如 32–64 GB，需管理员并重启），运行前关闭 WSL/多余浏览器窗口。当前检查时系统可用提交仅约 5 GB，未自动重启演示以免再次 OOM。

### 10.5 失速复测命令

```powershell
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Flight.FA18DStall"
.\Scripts\Test\RunTests.ps1 -ProjectFile "$env:TEMP\opencode\fa18dproj\CosmFoundry.uproject" -Game -TestFilter "CosmFoundry.Flight.FA18DStall+CosmFoundry.Flight.FA18DStability+CosmFoundry.Flight.FA18DSystems+CosmFoundry.Flight.F35ALaunch+CosmFoundry.Flight.F35ASupersonicPass+CosmFoundry.Baseline.AssemblyLaunch"
```
