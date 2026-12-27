# CF25R 固定翼面交接

![同尺度预览](CF25R_Fins.png)

在 VAB 的 Aerodynamic 分类选择以下四个已有部件。每个同名目录包含可编辑的 Blender 场景、米制 GLB、供 UE 使用的单位包围盒 FBX、预览图和 mechanisms.json。Blender 中隐藏的 EDIT 集合保留分件。

| 部件 | ID | 厚 × 展 × 高 m | 参考面积 m² | 干质量 kg | 三角面 |
|---|---|---|---:|---:|---:|
| Winglet | winglet | 0.12 × 1.6 × 1.8 | 1.5 | 40 | 6112 |
| Basic Fin | fin_basic | 0.16 × 2.2 × 2.6 | 2.5 | 60 | 6456 |
| Avionics Fin | fin_avionics | 0.18 × 2.8 × 3.2 | 3 | 100 | 7816 |
| Heavy Fin | fin_large | 0.25 × 3.2 × 4 | 8 | 200 | 7192 |

翼型沿局部 X 对称，展向 +Y，前缘朝 +Z。翼根滑座在 −Y。用根弦、梢弦和扣除滑座后的展长计算梯形投影面积。铭牌、散热片和加强件为外观细节。飞行继续使用目录物理代理和固定翼求解，未添加活动舵面。UE 简化凸包用于 VAB 拾取。

VAB 新径向放置将翼展对齐径向，镜像保持翼根朝内。旧设计保留保存的旋转。若旧翼面横置，可拆下重新吸附。FBX 暂存网格单独绕 Z 转半圈，抵消 UE 旧导入器对 Y 的翻转。不要再对导入后的资产附加旋转。

## 再生成

在仓库根目录运行。先设置 UE_5_8_ROOT 和 Blender 的可执行路径。导入使用现有 CF25 材质库，仅替换这四件资产，并重建拾取凸包。

```powershell
blender -b --python-exit-code 1 -P Tools/PartStudio/build_fins_real.py --
blender -b --python-exit-code 1 -P Tools/PartStudio/render_fins.py
$env:COSM_FINS_ONLY = '1'
try {
    & "$env:UE_5_8_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "$PWD/CosmFoundry.uproject" -EnablePlugins=PythonScriptPlugin -run=pythonscript "-script=$PWD/Tools/PartStudio/import_cf25r.py" -unattended -nullrhi -nop4 '-ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=0'
} finally {
    Remove-Item Env:COSM_FINS_ONLY
}
```

## 本地验证

- Blender 5.2.2 生成四组模型，验证米制 GLB 尺寸、切线与翼面积。UE 5.8 导入后均有一个拾取凸包。
- CosmFoundryEditor 编译通过。Part.CF25R、Part.Aero 和 Vab 共 11 项通过。检查了翼根顶点方向、原点、材质、尺寸、质量、气动系数和拾取。
- Rendered.VabEditor 通过。使用 Basic Fin 验证镜像及三向径向装配。
- Gameplay 的 LegacyCraft、VabBraceRoundTrip、VabLaunchPartsReservation、CF25RAscentToOrbit 共 4 项通过。入轨使用原厂 Pathfinder，未逐一试飞四种新翼面。
