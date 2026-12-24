# engine_forge — C2 复杂补燃发动机（M1 真实化第 2 件）

`part_id = engine_forge`，工程代号 `MB-X3-ENG-ENGINE-FORGE-A`（进入正式目录时计划升 revision B）。  
包络 2.5 × 3.2 m，原点居中，+Z 为推力/向上方向，喷口朝 −Z；喷口出口平面 z = −1.6 m。

设计原型：**C2 复杂补燃发动机 — 单室富氧补燃煤油机（YF-100 类工程重建）**，不是 YF-100/RD-180 复制件。

| 文件 | 内容 |
|---|---|
| `engine_forge.glb` | 真实米制 GLB（Y-up），单网格 86,700 三角面，13 个材质槽 |
| `SM_engine_forge.fbx` | 单位立方体映射 FBX，配合目录 `MeshScaleM = 2.5, 2.5, 3.2` |
| `engine_forge.blend` | 可编辑源场景（`EDIT  engine_forge` 集合 + 合并网格） |
| `mechanisms.json` | 主组件、万向节、TVC、接口与统计 |
| `engine_forge.png` | 整机 3/4 主视图 |
| `engine_forge_powerhead.png` | 动力头近景 |
| `engine_forge_upper.png` | 上部斜视近景 |

## 重建与校验

```powershell
& "E:\blender\blender.exe" --background --python Tools\PartStudio\build_engine_forge_real.py -- Art\CF25R\engine_forge
python Tools\PartStudio\validate_engine_forge_real.py
```

## 结构摘要（对比旧 CF25）

- 旧版：4 个 TVC 作动筒、装饰性环向冷却管、喷管分段折线明显。
- 新版：
  - 顶部 2.49 m 安装环 + 36 螺栓 + 4 根管状推力斜撑 + 中央万向节球铰/十字耳轴/下叉架/推力锥
  - **恰好 2 个 TVC 作动筒**（315° 与 45° 方位，正交平面），含伺服阀块、液压软管、上下叉耳与销轴
  - 再生冷却推力室 + 平滑化钟形喷管 + 出口加强环（z=−1.6）+ 碳-碳内衬 + 8 道环向加强/集液环
  - 双蜗壳主涡轮泵：液氧泵（下）+ 涡轮蜗壳（中）+ 煤油泵（上）+ 轴承壳体 + 煤油轴向入口/波纹管 + 液氧弯管入口
  - 富氧预燃室胶囊 + 金色隔热包覆的预燃室→涡轮热气导管、涡轮排气→喷注器导管
  - 高压液氧主管 + 主氧阀（带气动执行器）；煤油泵排出管、主燃料阀、再生冷却进液管、出口回流管
  - 热交换器、预燃室燃料供给管、点火器、压力测点/吹除管、数据铭牌
- 13 个 `MB.*` 材质槽（因多金属/隔热/碳-碳分区略高于 8 槽目标，集成前合并）。

## 限制

- 86,700 三角面，高于早期 15–35k 的主部件预算；后续需 LOD1/减面与公用材质槽合并。当前优先保证主视图近景质量。
- 未导入 `/Game`，未改 C++ 目录、推力/Isp 数值或默认载具；先作为 `Art/CF25R` 暂存资产。
- 管路拓扑为 B 级工程重建；待 NASA RS-25 / MIT 循环资料与 YF-100 公开结构资料核对后再细调。
