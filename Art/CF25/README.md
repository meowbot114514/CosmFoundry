# CF25 第一套 2.5 m 级可装配部件

![部件对照](CF25.png)

这是四个可独立替换的近景展示模型。以目录的尺寸、质量和连接规则为准。默认载具、存档和物理参数保持原样。整套装配示例只演示接口位置，未包含降落、姿控或载人返回配置。

| 目录 ID | 高度 m | 上下节点 Z m | 装配中心 Z m | 三角形 | 功能外观 |
|---|---:|---:|---:|---:|---|
| pod_mk2 | 2.60 | ±1.30 | 5.00 | 15,784 | 陶瓷压力舱、飞行窗、侧舱门、顶部盖板 |
| decoupler_m | 0.80 | ±0.40 | 3.30 | 16,368 | 中空承力环、锁块、分离缝与琥珀色识别带 |
| tank_m | 6.00 | ±3.00 | −0.10 | 23,664 | 绝热壳、加强裙、焊缝、外置管路罩与加注口 |
| engine_forge | 3.20 | ±1.60 | −4.70 | 29,976 | 推力架、双泵、作动筒、冷却管、开口喷管及内衬 |

## 查看和编辑

- [整套装配](CF25_stack.glb)和单件 GLB 使用米制尺寸，glTF 采用 Y 向上。装配原点在 12.6 m 全高的中点，四个部件各为一个独立网格。
- [Blender 源场景](CF25.blend)以 Z 为轴，鼻端朝 +Z，喷口朝 −Z。默认显示合并后的四个部件。编辑时隐藏对应合并网格，打开同名 EDIT 集合。各集合处于零件局部原点，编辑源与合并成品没有自动联动。
- 推荐把设计修改写入 [构建脚本](../../Tools/PartStudio/build_cf25.py) 后重新生成。源脚本清空当前 Blender 场景，只在新的后台进程中运行。需要 Blender 4.3 与内置 glTF 和 FBX 导出器。
- 所有锐边、管路、文字与封闭截面均为几何体。UV0 自动展开，使用无贴图 PBR 色板。未制作骨骼、动画、蒙皮、损伤状态、低模或手工纹理图集。

## UE 5.8

在游戏控制台输入 `cosm.Parts.CF25 1`，再新建上述目录部件。输入 `cosm.Parts.CF25 0` 后新建部件恢复原外观。已经实例化的部件不会自动换模。资产位置为 `/Game/CF25`。未装入资产时保留原几何体。发布构建需要将软引用的该目录纳入 Cook 清单。

静态网格 SM_*.fbx 在每个轴上归一化为 1 m，导入时启用 Convert Scene Unit。UE 原始包围盒为 100×100×100 cm，中心为零。行业常用的真实尺寸 GLB 在这里仅供查看和交换，避免再乘一次部件尺寸。当前 VAB 的选中和预览色可能覆盖第 0 槽。第 0 槽统一使用 Hull.Silver。

拾取使用简化凸包，会跨过分离环与喷口的空心区域。飞行物理继续使用既有 Physics.SizeM、质心、连接节点和推力方向。后续独立部件需要额外定义活动机构的枢轴、开合包络和喷流特效点，不应从渲染三角形反推质量。整套共 85,792 个三角形、25 个材质槽，现阶段适合单箭近景，批量载具还需制作 LOD 和合批材质。

## 重建与检查

在项目根目录使用新的输出目录，确认结果后再替换源文件。

```powershell
blender --background --python Tools/PartStudio/build_cf25.py -- Saved/CF25
blender --background --python Tools/PartStudio/render_sheet.py -- Saved/CF25
python Tools/PartStudio/validate_cf25.py
```

校验脚本读取 Art/CF25。已有 uasset 时不必重新导入。首次导入空目录可用 UE PythonScriptPlugin 运行 [import_cf25.py](../../Tools/PartStudio/import_cf25.py)，需要旧版 FBX 导入路径，脚本拒绝覆盖已有网格。

```powershell
$project = (Resolve-Path CosmFoundry.uproject).Path
$script = (Resolve-Path Tools/PartStudio/import_cf25.py).Path
& "$env:UE_5_8_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $project -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$script" -unattended -nullrhi -nop4 -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0
.\Scripts\Test\RunTests.cmd -TestFilter CosmFoundry.Part.CF25
```

## 交接和验证

2026-12-24 基于 bb4ea70 从地表工作树分出 art/cf25-parts-1224 独立开发，未改动并行分支的四支腿装配。UE 5.8 导入并重新载入四件静态网格，简化拾取碰撞和 PBR 材质槽检查通过。常规 Build.cmd 遇到另一工作树的 Live Coding 锁，采用同一引擎 Build.bat 对本工作树加 -NoHotReloadFromIDE 编译成功，详见 Saved/CF25LocalBuild.log。Tests-20261224-214945 通过 227/227。启用 CF25 后 GameplayTests-20261224-215132 中 VabBraceRoundTrip 与 VabLaunchPartsReservation 均通过。这两个用例不等于完成整套四件火箭的实飞验证。图版由 Blender Cycles 渲染，未验证 UE 最终光照、整箭点火、分离和发行包。
