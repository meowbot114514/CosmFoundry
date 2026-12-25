# cfp-000002 — 2.5 m Payload Attach Fitting（PAF，CF25R 真实化首版）

`part_id = cfp-000002`（预留 ID 转原型暂存），工程代号 `MB-X3-PAY-PAF-PAF25-A`。  
包络 **2.5 × 0.45 m**，原点居中，+Z 朝载荷/航天器侧。

| 文件 | 内容 |
|---|---|
| `cfp-000002.glb` | 真实米制 GLB（Y-up），单网格 **34,024 三角面**，11 个 `MB.*` 材质槽 |
| `SM_cfp-000002.fbx` | 单位立方体映射 FBX（目录 / 预览 `MeshScaleM = 2.5, 2.5, 0.45`） |
| `cfp-000002.blend` | 可编辑源场景（`EDIT  cfp-000002` 集合 + 合并网格） |
| `mechanisms.json` | 接口/端口/统计 |
| `cfp-000002.png` | 3/4 主视图 |
| `cfp-000002_top.png` / `_base.png` / `_detail.png` | 俯视 / 底部接口 / 近景 |

## 重建与校验

```powershell
& "E:\blender\blender.exe" --background --python Tools\PartStudio\build_paf_real.py -- Art\CF25R\cfp-000002
python Tools\PartStudio\validate_batch2_real.py
```

## 结构摘要

- **下接口环（Al-Li）**：Ø2.484 m 外径、z = −0.225…−0.125，36 颗 M36 级六角螺栓（螺栓头到 z=−0.225）+ 4 吊耳（到 r=1.250）+ 12 琥珀索引标记 + 4 铜接地搭片。
- **锥形碳纤维壳体**：下半径 1.185 m（z=−0.145）→ 上半径 0.665 m（z=+0.145），壁厚 30 mm；16 条 Al-Li 帽形外部桁条 + 2 道阳极化环框（各 24 颗铆钉）。
- **上 Marman 接口环（Al-Li，1.25 m 级）**：z = 0.120…0.200，外半径 0.665 m，24 颗螺栓（到 z=0.216）+ 4 个分离弹簧推杆（Titanium 壳体、Brass 顶帽、红色保险点，顶点 z=0.225）+ 4 个对准耳块 + 钛合金见证环带。
- **端口**：2 个螺栓检修口（方位 90°/270°）；2 个放气/吹除口（337.5°/202.5°）；2 个电气脐带连接器（135°/315°，6 针 Brass 触点 + CopperBraid 线束下降到下环）。
- **标识**：`PAF-25/125` 数据铭牌、`NO STEP`、琥珀流向箭头、`REMOVE BEFORE FLIGHT`。
- 统计：322 个可编辑组件、11 材质槽、max_r 1.2500 m；校验 `PASS`。

## 说明与未完成

- 包络高度 0.45 m 为本暂存设计选择的暂定值（预留件尚无目录尺寸）；接入目录时以其为准或再评审。
- 未建立内部结构（锥壳仅外壁 + 内壁薄壳）；Marman 夹带本身属于上级/分离接口，不在 PAF 内。
- 未导入 `/Game`；预留状态未改，等集成窗口统一转 active。
