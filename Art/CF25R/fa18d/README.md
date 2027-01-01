# fa18d — F/A-18D Hornet 单件飞行器（目录部件）

[预览](fa18d.png) · [碰撞凸包三视图](verification/fa18d_collision_hulls.png)

| 文件 | 用途 |
|---|---|
| `FA18D_source.blend` | 用户提供的 `FA18D_V26_Motion.blend` 原始备份（未改动；255 个网格对象、111 个带 `channel` 的动画组、1,969,174 三角面、192 帧动作） |
| `fa18d_asset.blend` | 目录用单网格场景（8 个 `MB.*` 槽、35,765 三角面、包围盒中心为原点） |
| `fa18d.glb` | 米制 Y-up 目录预览网格（4.660 × 11.430 × 17.067 m，居中） |
| `SM_fa18d.fbx` | 单位立方归一（`Visual.MeshScaleM` = 4.660 × 11.430 × 17.067 m），8 材质槽；VAB/目录静态预览 |
| `parts/SM_fa18d_body.fbx` | 飞行用机体（真实米制局部坐标，59,699 三角面）；飞行时替换目录整机网格 |
| `parts/SM_fa18d_p_*.fbx` | 111 个可动组件（各自动画组的局部枢轴网格，真实米制；共 59,764 三角面） |
| `fa18d_articulation.json` | 111 个组件的父子关系、静止局部变换、通道、旋转轴/增益或平移向量（由 Blender 动作/枢轴生成） |
| `fa18d_collision_hulls.json` | 21 个严格镜像对称凸碰撞包（1,174 顶点、88.44 m³，覆盖 99.77% 源顶点，最大外露 20 mm） |
| `fa18d_aero_components.json` | 38 个气动分区的真实几何描述（源网格/凸包导出的 OBB 中心/局部尺寸/后掠外倾四元数 + 标定气动中心），由 `Tools/PartStudio/extract_fa18d_aero_geometry.py` 生成 |
| `fa18d.png` | 960×960 目录预览（Cycles） |
| `mechanisms.json` | 尺寸、面数、材质槽、三角面预算摘要 |
| `verification/fa18d_collision_hulls.png` | 原始网格点云 + 21 凸包顶/侧/前视图 |
| `work/` | 离线凸包拟合用的原始网格导出（`.npz/.json`，可由 `export_fa18d_mesh.py` 重新生成） |

## 模型与坐标系

源场景为美术坐标（X=右翼展、Y=机尾方向、Z=上；机鼻朝 −Y）。游戏部件坐标系为 +X 上、+Y 右翼展、+Z 机鼻，原点在静止姿态包围盒中心。源点到部件坐标：`(z−zc, x−xc, −(y−yc))`（zc=2.3300 m, xc≈0, yc≈−0.0017 m）。

Blender 原文件带 112 个动作（`D_*` 与 `Display_Deck_clearance`），每个对象有自定义属性 `channel`、`axis`、`preview`。模型动作是演示时间线，不适合作运行时动画；构建脚本从中提取每个可动对象的局部旋转轴/范围与实际平移方向，改为由 `AVessel` 的飞行/系统状态驱动。13 个静态父级（如折叠翼、副翼/襟翼硬件、起落架支柱、舱门、梯子）合并到最近可动祖先的局部枢轴网格中。

**坐标系约定**：`parts/SM_fa18d_p_*.fbx` 的顶点是部件系（+X 上、+Y 右、+Z 机头）相对各自动画对象枢轴的局部坐标；因此 `fa18d_articulation.json` / `CosmFA18DArticulation.inl` 中 111 个部件的 `rest_quat_xyzw` 均为单位四元数，`rest_loc_cm` 为子枢轴减父枢轴的部件系偏移（cm），旋转轴与平移向量已按源对象静止姿态旋转到部件系。`build_fa18d.py` 2026-12-31 修复了此前误把对象局部 RestQuat 再乘到已对齐网格上的二次旋转问题（该问题曾导致演示中机翼/尾翼/舵面拼装“碎裂”）。

可动通道（C++ `CosmFA18DArticulation::EChannel`）：襟副翼/襟翼/前缘缝翼、左右平尾、左右方向舵、减速板、起落架收放（支柱/斜撑/机轮/舱门/前起落架撑杆/防扭臂/轮架）、前轮转弯、发射杆、座舱盖（框/举升/作动筒）、登机梯、着舰钩、外翼折叠、发动机喷口鱼鳞片与密封片（各 24 片）、风扇/涡轮转子、机轮滚动、主起落架缓冲支柱压缩。

## 重建

```powershell
& "E:\Blender\blender.exe" --background --python Tools/PartStudio/build_fa18d.py -- `
  --source Art/CF25R/fa18d/FA18D_source.blend --out Art/CF25R/fa18d `
  --tris 120000 --full-tris 39000 --samples 20
& "E:\Blender\blender.exe" --background --python Tools/PartStudio/export_fa18d_mesh.py -- `
  --blend Art/CF25R/fa18d/FA18D_source.blend --out Art/CF25R/fa18d/work/fa18d_detailed
python Tools/PartStudio/build_fa18d_hulls.py
python Tools/PartStudio/generate_fa18d_airframe_table.py
python Tools/PartStudio/generate_fa18d_articulation_table.py
python Tools/PartStudio/validate_fleet.py fa18d
```

UE 导入（目录静态网格 `/Game/CF25/SM_fa18d`）：

```powershell
$env:COSM_FLEET_IDS = 'fa18d'
& "$env:UE_5_8_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" (Resolve-Path CosmFoundry.uproject).Path `
  -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$(Resolve-Path Tools/PartStudio/import_fleet.py).Path" `
  -unattended -nullrhi -nop4 -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0
```

UE 导入（飞行可动部件 `/Game/CF25/fa18d/SM_fa18d_*`，112 个）：

```powershell
& "$env:UE_5_8_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" (Resolve-Path CosmFoundry.uproject).Path `
  -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$(Resolve-Path Tools/PartStudio/import_fa18d_parts.py).Path" `
  -unattended -nullrhi -nop4 -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0
```

参数来源、气动模型、凸包与验证见 [F/A-18D 接入与验证](../../../Docs/Verification/FA18D_AIRCRAFT_2026-12-31.md)；优化前几何一致性绘图与 31 例 SU2 分块体校核见 [F/A-18D 几何与 SU2 校核](../../../Docs/Verification/FA18D_GEOMETRY_AND_SU2_2026-12-31.md)；真实几何气动升级与可动部件联动优化见 [F/A-18D 真实几何气动优化](../../../Docs/Verification/FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md)。
