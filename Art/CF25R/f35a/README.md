# f35a — F-35A Lightning II 单件飞行器（目录部件）

[预览](f35a.png) · [气流验证图](verification/f35a_cutaway_full.png)

| 文件 | 用途 |
|---|---|
| `F35A_source.blend` | 用户提供的原始展示模型备份（未改动，886 对象 / 755,132 三角面） |
| `F35A.blend` | 进气/引擎打通后的美术主场景（`Tools/PartStudio/build_f35a_airflow.py` 生成）；机鼻 −X、+Y 左、+Z 上 |
| `airflow_report.json` | 气流自检报告（封闭流形、9+9 进气流线、96 外涵射线、161 加力射线、喷口首撞统计） |
| `verification/*.png` | 进气道口、喷口内景、Y=0 剖视（`Tools/PartStudio/render_f35a_airflow.py` 生成） |
| `f35a_asset.blend` | 目录单网格场景（色板重映射 + Decimate，39,384 三角面；部件坐标系 +Z 机头、+X 升力、+Y 右翼展） |
| `f35a.glb` | 米制 Y-up 单网格（3.323 × 10.722 × 15.670 m，居中） |
| `SM_f35a.fbx` | 单位立方归一（`Visual.MeshScaleM`），7 个 `MB.*` 材质槽，槽 0 = `MB.AlLithium2195` |
| `f35a.png` | 960×960 目录预览（Cycles） |
| `mechanisms.json` | 尺寸、面数、材质槽、气流/引擎摘要 |

## 重建

```powershell
& "E:\Blender\blender.exe" --background Art/CF25R/f35a/F35A_source.blend `
  --python Tools/PartStudio/build_f35a_airflow.py -- --output Art/CF25R/f35a/F35A.blend --report Art/CF25R/f35a/airflow_report.json
& "E:\Blender\blender.exe" --background Art/CF25R/f35a/F35A.blend `
  --python Tools/PartStudio/build_f35a.py -- --out Art/CF25R/f35a --tris 40000 --samples 24
& "E:\Blender\blender.exe" --background Art/CF25R/f35a/F35A.blend `
  --python Tools/PartStudio/render_f35a_airflow.py -- --out Art/CF25R/f35a/verification
python Tools/PartStudio/validate_fleet.py f35a
```

UE 导入（`/Game/CF25/SM_f35a`，生成 DOP10Z 凸包碰撞；仅在目录部件需要更新时运行）：

```powershell
$env:COSM_FLEET_IDS = 'f35a'
& "$env:UE_5_8_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" (Resolve-Path CosmFoundry.uproject).Path `
  -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$(Resolve-Path Tools/PartStudio/import_fleet.py).Path" `
  -unattended -nullrhi -nop4 -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0
```

模型与游戏参数来源、[气动/推进标定与限制](../../../Docs/Verification/F35A_AIRCRAFT_2026-12-29.md)。起落架为游戏内按 `LandingGearPointsM`（前轮 `(-2.56, 0, 4.60)`、主轮 `(-2.26, ±1.20, -2.10)` m）生成的前三点轮式接触点 + 程序化支柱/机轮视觉，网格本身保持收轮外形；跑道与横向起飞见 [跑道与横向起飞](../../../Docs/Verification/RUNWAY_TAKEOFF_2026-12-29.md)。
