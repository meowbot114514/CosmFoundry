# AeroCfd — 离线气动数据管线（Phase 4）

本目录属于 [Aero CFD 路线图](../../Docs/Design/AERO_CFD_ROADMAP.md) 的第 4 阶段：把“资料/CFD → 响应表 → 运行时模型 → 校核”做成可重复执行的离线管线。**这里的脚本不进入游戏进程，也不会在游戏里运行 CFD。**

## 目录内容

| 文件 | 用途 |
| --- | --- |
| `aero_cfd_pipeline.py` | 离线生成、校验、SU2 配置/运行入口（纯标准库，无需额外 Python 包） |
| `su2/cases.json` | 12 类规范原形/代表装配的 SU2 RANS 算例矩阵（Mach、攻角、参考量、网格拓扑说明） |
| `su2/generated/` | `su2 --generate-configs` 按需生成的 SU2 `.cfg` 模板（不提交网格，不伪造结果） |
| `../../Tools/AeroReferenceData/generated/` | `generate` 产出的紧凑 CSV 与 `provenance.json` |

## 两条数据层

1. **降阶离线层（`generate` / `validate`，当前环境可执行）**
   - 修正牛顿流局部压力 `Cp_max(M, γ=1.4)`（NACA Report 1135 正激波后总压公式，M→1 为 1.2756，M→∞ 1.8393）。
   - 圆柱横流 `Cd_cross(M) = (2/3) Cp_max(M)`（压力在迎风半圆积分，参考面积 D·L），供运行时在 `M≥1.0` 从经验跨声速横流向牛顿流平滑混合；`Tools/AeroReferenceData/generated/cylinder_crossflow_modnewtonian.csv` 是运行时 `CrossflowCd` 的离线对照表，C++ 测试 `CosmFoundry.AeroValidation.LocalPressureModel` 逐点核对。
   - 法向平板 `Cd_normal = Cp_max(M)` 表。
   - 矩形翼马蹄涡格法（VLM，24 展向条带、1/4 弦束缚涡 + 3/4 弦配置点 + 远尾涡）计算不可压有限翼升力线斜率；与 Helmbold 近似偏差 ≤5.4%，与 Prandtl `2πAR/(AR+2)` 的差异作为低展弦比参考一并列出。VLM 用于后续机翼标定，**不是实验数据**。
   - 这些表是确定性的“工程降阶/解析”结果，文件头和 `provenance.json` 明确标注方法、公式与容差，不冒充 RANS/LES 或风洞实验。
2. **SU2 CFD 层（`su2 --generate-configs` / `--run`）**
   - 按 `su2/cases.json` 批量生成 `.cfg`（RANS SST、Roe+MUSCL、3000 迭代），覆盖：圆柱横流、法向平板、TN D-3088 钝头锥 d/D=0.4/0.8、球、立方体、Apollo 浅球冠/完整返回舱、AGARD-B 三角翼、串联圆柱、并联助推器、翼身干扰。
   - 网格需按 `mesh` 字段用 gmsh/Pointwise 等生成同名的 `mesh_<case>.su2`（本仓库不携带大网格）。
   - 当前环境未安装 `SU2_CFD`：`--run` 会明确报告缺少求解器并返回非零退出码，**不会写出伪造的 CFD 结果**。安装 SU2 后可直接运行并用同一套目录输出来做网格收敛/风洞对照。

## 用法

```powershell
# 生成降阶响应表（写入 Tools/AeroReferenceData/generated/）
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py generate

# 校验公式极限、生成表、已有风洞参考资料与 SU2 算例矩阵
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py validate

# 生成 SU2 配置模板；有 SU2_CFD 时再执行
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py su2 --generate-configs --out "$env:TEMP\su2cfg"
python -X utf8 Tools\AeroCfd\aero_cfd_pipeline.py su2 --run --out "$env:TEMP\su2cfg"
```

当前 `validate` 全部通过（20 行圆柱横流节点、7 个展弦比 VLM、5 份风洞参考文件行数/表头、12 个 SU2 算例）。详细结果见 [AERO_CFD_PIPELINE_2026-12-29.md](../../Docs/Verification/AERO_CFD_PIPELINE_2026-12-29.md)。

## 参考数据与许可

- 公式来源：NACA Report 1135（1953，公有领域 NASA/NACA 报告）；Helmbold/Prandtl 有限翼近似为教科书公式（仅作对比）。
- 已入库风洞参考（由本管线只读核对行数/表头，来源与容差见 [AERO_REFERENCE_DATA.md](../../Docs/Design/AERO_REFERENCE_DATA.md) 与 `Tools/AeroReferenceData/README.md`）：HB-2（Damljanović 2025，CC BY 4.0）、AGARD-B（Damljanović 2020，开放获取）、Apollo CM（NASA TN D-3890 / AEDC-TR-67-238，公有领域）、锥体（NASA TN D-3088，公有领域）、球体（TN D-8120 / TN D-5600，公有领域）。
- 新增离线表只写入派生数值和生成脚本/元数据；修改模型前必须先用现有风洞表校验，不针对单一工况拟合。
