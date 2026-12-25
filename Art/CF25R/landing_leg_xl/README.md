# landing_leg_xl — LT-3 Heavy Leg：可调斜向 + 两级伸缩着陆腿（CF25R 真实化首版）

`part_id = landing_leg_xl`（旧 active 目录件，显示名 `LT-3 Heavy Leg`），工程代号 `MB-X0-REC-LEG-LT3-A`。  
暂存资产按**展开检查姿态**建模：**斜向 24°**、两级伸缩杆伸出、足垫着地；尺寸 **1.60 × 0.50 × 2.87 m**（X×Y×Z）。目录标称折叠包络仍为 0.5 × 0.5 × 2.8 m（见 `mechanisms.json.envelope_m.stowed_catalog_m`）。

| 文件 | 内容 |
|---|---|
| `landing_leg_xl.glb` | 真实米制 GLB，单网格 **28,194 三角面**，12 个 `MB.*` 材质槽 |
| `SM_landing_leg_xl.fbx` | 单位立方体映射 FBX（`MeshScaleM = 1.5982, 0.50, 2.8656`，按展开包围盒） |
| `landing_leg_xl.blend` | 可编辑源场景（`EDIT  landing_leg_xl` + 合并网格） |
| `mechanisms.json` | 斜向角/索引位/作动器/伸缩行程/足垫/统计 |
| `landing_leg_xl.png` | 整体 3/4 主视图（24° 斜向展开） |
| `landing_leg_xl_angle.png` | 顶部耳座 + 角度扇板 + 锁销 + 斜向调节作动器近景 |
| `landing_leg_xl_trim.png` | 斜向调节丝杠作动器 + 角度扇板特写 |
| `landing_leg_xl_foot.png` | 活塞杆/两级伸缩密封 + 球铰足垫近景 |

## 重建与校验

```powershell
& "E:\blender\blender.exe" --background --python Tools\PartStudio\build_landing_leg_xl_real.py -- Art\CF25R\landing_leg_xl
python Tools\PartStudio\validate_batch2_real.py
```

## 机构摘要

- **机身安装与耳座**：Al-Li 机身安装板（6 颗螺栓 + 顶部法兰）+ 2 个钛合金耳板 + Ø84 mm Steel 枢轴销 + 端盖 + 红色锁定销；耳板内夹住可转动的腿头块与 Al-Li 颈圈。
- **可调斜向（角度扇板 + 锁销）**：阳极化扇形角度板（半径 0.145…0.262 m，方位 5°…48°），沿弧布置 **8 个 Brass 索引衬套（9°、14°、19°、24°、29°、34°、39°、44°，步进 5°）**；当前在 **24°** 位插有 Steel 锁销 + 红色拉环；扇板背面有 4 个白色角度刻度。
- **斜向角调节作动器**：机身支架下耳（A 点）↔ 外筒抱箍耳（B 点）之间的**对角丝杠作动器**（长 ~0.42 m）：锚点眼环、阳极化齿轮箱、侧置电机筒、外管、Brass 锁紧螺母、Steel 丝杠（带 3 道螺纹环）、杆端眼环 + 销轴；Dy 向引出线束到连接盒。伸缩该作动器即可改变腿的斜向角（展开 9°…44° 可调）。
- **两级伸缩主支柱**：
  - 外筒（钛合金 Ø0.21 m）：白色陶瓷防热护套（2 道阳极化卡箍 + 锁紧块）、上端卡环、下端 Gunmetal 压盖螺母、2 个 Brass 液压接头；
  - 第二级中套筒（钛合金 Ø0.155 m，行程至 2.05 m）：阳极化限位环、压盖螺母、两道深色密封刮圈（wiper）；
  - 第三级活塞杆（Steel Ø0.11 m）伸出至 2.53 m，末端钛合金叉耳与球头；
  - 额定伸缩行程约 **0.90 m**（两级合计）。
- **液压附件**：侧置蓄能器（阳极化筒体 Ø0.09 m + 2 道卡箍臂）、2 根 CopperBraid 编织软管（各接上下液压口）+ 3 个管夹。
- **足垫（球铰 + 万向）**：Steel 球头 + 钛合金踝座 + 3 根 Steel 万向拉杆（Brass 两端）；钛合金足垫 Ø0.50 m（4 条径向筋、8 颗边缘螺栓）、底部 **Ablator 烧蚀防热盘** + 深色压圈。
- **标识**：护套外侧 `LT-3 / HEAVY LEG / TELESCOPIC 2-STAGE / 24° OBLIQUE 22 m/s` 数据铭牌（含 4 颗螺钉与琥珀条）；护套底部琥珀见证环。
- 统计：135 个可编辑组件、12 材质槽；校验 `PASS`。

## 说明与未完成（请重点检查）

- **ID 假定**：没有新增预留 ID，直接使用了目录现有的 `landing_leg_xl`（LT-3 Heavy Leg）作为“可调斜向的伸缩着陆腿”；如果你希望它是新部件 ID 或改用 `landing_leg_m`，可立即改名。
- **姿态**：暂存模型是斜向 24° 展开态，包围盒 1.60 × 0.50 × 2.87 m 大于目录折叠包络 0.5×0.5×2.8；接入游戏时需要折叠/展开动画（或改目录 DimsM 为展开包络）。`mechanisms.json` 记录了铰链轴、索引角与伸缩行程供后续动画使用。
- 静态资产只做了 24° 单一姿态；9°…44° 各档姿态和收拢状态未另出网格；未导入 `/Game`。
