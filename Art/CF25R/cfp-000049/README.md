# cfp-000049 — Quad RCS Nozzle Block（四喷口 RCS 喷口组，CF25R 真实化首版）

`part_id = cfp-000049`（统一不透明永久 ID，`cfp-NNNNNN` 顺序，接在 ATL-1 `cfp-000048` 之后），  
工程代号 **`MB-X0-RCS-RCSBLOCK-QUAD4-A`**（`manufacturer-series-part_type-part_name-variant-revision`：MB / X0 通用 / RCS / RCSBLOCK / QUAD4 / A），显示名 `Quad RCS Nozzle Block / 四喷口 RCS 喷口组`，身份状态 `reserved`（已分配 ID、未入目录）。

坐标系：安装底面朝局部 **−X**（贴箭体），+X 朝外，+Z 向上；原点在包围盒中心。  
包络 **0.3125 × 0.5017 × 0.5017 m**（深 × 宽 × 高）。

| 文件 | 内容 |
|---|---|
| `cfp-000049.glb` | 真实米制 GLB，单网格 **28,798 三角面**，13 个 `MB.*` 材质槽 |
| `SM_cfp-000049.fbx` | 单位立方体映射 FBX（`MeshScaleM = 0.3125, 0.5017, 0.5017`，按最终包围盒） |
| `cfp-000049.blend` | 可编辑源场景（`EDIT  cfp-000049` + 合并网格） |
| `mechanisms.json` | 4 喷口方位/外倾角、双阀、安装接口、统计 |
| `cfp-000049.png` | 3/4 主视图（4 个外倾 35° 的小喷管 + 金色 MLI + 双阀 + 线束） |
| `cfp-000049_nozzle.png` | 喷口特写（热变色 Inconel 钟形喷管、加强箍、出口唇环、碳-碳内衬） |
| `cfp-000049_mount.png` / `_top.png` | 背面安装板视图 / 俯视图 |

## 重建与校验

```powershell
& "E:\blender\blender.exe" --background --python Tools\PartStudio\build_cfp_000049_real.py -- Art\CF25R\cfp-000049
python Tools\PartStudio\validate_cfp_000049_real.py
```

## 结构摘要

- **安装**：Al-Li 安装底板（0.30 × 0.29 m，板厚 40 mm），4 颗 M30 级安装螺栓（带垫圈，外露）+ 中央 2 个 Steel 定位销；阳极化隔热垫；4 片 Al-Li 角撑把底板连到钛合金阀块。
- **阀块/总管**：Ti‑6Al‑4V 中央阀块（0.15 m 立方），上下各覆 **GoldMLI 金色多层隔热毯** + 2 道阳极化扎带（上下左右四边 + 钛扣）。
- **4 个 RCS 喷口**：分别朝 **+Z、−Z、+Y、−Y**，各自向箭体外侧（+X）**外倾 35°**（4×35° 呈 X 形四喷口，排气不冲箭体）：
  - 阳极化安装颈圈（6 螺栓）+ Ti 阀/喷注器本体 + Inconel 喷注头；
  - Inconel 催化/燃烧室 + 2 道金色加热带 + Gunmetal 喉部环；
  - **热变色 Inconel 钟形喷管**（收敛-扩张型线，出口 Ø82 mm，壁厚 6 mm）+ 2 道 Inconel 加强箍 + 出口唇环 + 可见的 **碳‑碳内衬环**；
  - 每个喷口 1 根 Steel 推进剂供给管（Brass 接头螺母）从阀块引出。
- **双冗余电磁阀**：2 个阳极化电磁阀筒（Ø58 mm × 124 mm）分列阀块 ±Y 侧，上下 Gunmetal 端盖 + Brass 接嘴；各带深色电连接器与 **CopperBraid 编织线束** 接到安装板下角的 **9 针 Brass 插针连接盒**。
- **推进剂入口**：阀块底部（−Z）Steel 管嘴 + Brass 六角接头 + **红色保护帽**（带 Steel 系绳）。
- **标识**：阀块外侧 `RCS-4Q / 4 x 220 N` 数据铭牌（ANOD 板 + 白字）。
- 统计：**141 个可编辑组件、13 材质槽、max_r 0.2638 m**；校验 `PASS`。

## 说明与未完成

- 单组四喷口按 4×220 N 单组元（肼类）压力 fed 简化建模；喷口外倾 35° 为工程折中值（真实型号常见 15°–45°），安装板 4 螺栓 + 2 销为通用机械接口，实际集成按箭体站位重定孔位。
- 只有静态网格；阀门/喷口摆动、羽流与热态未制作。
- 未导入 `/Game`；身份注册表状态 `reserved`，进入目录时再转 `active`。
