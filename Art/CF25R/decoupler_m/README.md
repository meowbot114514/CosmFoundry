# decoupler_m — 2.5 m Marman 夹带式分离总成（真实化第 2 版：低矮 0.45 m）

`part_id = decoupler_m`，工程代号 `MB-X3-SEP-DECOUPLER-TD25-A`（进入正式目录时计划升 revision B）。  
包络 **2.5 × 0.45 m**，原点居中，+Z 向上，CBOD 位于 −Y；分离面仍为 z=0。

> 2026-12-25 第 2 版变更：按要求把分离环高度从 0.80 m 降到 0.45 m（“分离环有点厚/高度有点高了”）。几何仍按原 0.80 m 比例编写，再在 Z 方向整体 ×0.5625 压缩；所有径向尺寸（Ø2.5 m 夹带/法兰/接口环、螺栓圆、CBOD 面板、V 形夹块、捕获器、弹簧/脐带/导向销位置）保持不变，机构组与材质槽不变，仅高度与沿 Z 的行程数值按同比例收紧。

| 文件 | 内容 |
|---|---|
| `decoupler_m.glb` | 真实米制 GLB（Y-up），单网格 65,648 三角面，11 个材质槽 |
| `SM_decoupler_m.fbx` | 单位立方体映射 FBX，配合目录 `MeshScaleM = 2.5, 2.5, 0.45` |
| `decoupler_m.blend` | 可编辑源场景（`EDIT  decoupler_m` 集合与合并网格） |
| `mechanisms.json` | 机构组、锁定状态、6 步释放序列、分离面、统计 |
| `decoupler_m.png` | 3/4 主视图（低矮夹带环） |
| `decoupler_m_cbod.png` | CBOD / 夹带 / 夹块 / 捕获器近景 |
| `decoupler_m_top.png` | 俯视内孔：分离弹簧、脐带、导向销 |

## 重建与校验

```powershell
& "E:\blender\blender.exe" --background --python Tools\PartStudio\build_decoupler_real.py -- Art\CF25R\decoupler_m
python Tools\PartStudio\validate_decoupler_real.py
```

脚本使用 Blender 5.2.2 LTS 验证通过；每次运行清空场景并从零生成，不依赖源 `.blend`。

## 机构摘要（全部保留）

- 上/下铝锂安装法兰（各 36 螺栓）+ 适配壳体 + 24 条外部桁条（高度随 Z 压缩）
- 上/下接口环，分离面 Z=0，锁定间隙约 2.3 mm（原 4 mm × 0.5625）
- 18 个 V 形夹块 + 窄不锈钢夹带（355° 弧段）
- CBOD：壳体、面板、飞轮、2 根冗余切向张力螺栓、红色止动销、线缆
- 8 个弹片式夹带捕获器（钩住夹带上缘）
- 4 个内置分离弹簧/推杆 + 2 对内置脐带 + 3 个内置导向销
- 当前只有锁定状态网格；打开/分离状态与动画尚未生成（弹簧行程元数据按比例更新为 22.5 mm）

## 限制

- 不是 Taurus / Qwksep / Delta IV 的复制件，也未按真实图纸尺寸标定；为 B 级工程重建。
- 第 2 版只改了高度（0.80 → 0.45 m）；直径、机构与外观细节沿用首版。
- 未导入 `/Game`，未改 C++ 目录与默认载具；先作为 `Art/CF25R` 暂存资产。
- 11 个材质槽继承当前原型调色板；集成前需合并公用槽并补 UE 材质映射。
