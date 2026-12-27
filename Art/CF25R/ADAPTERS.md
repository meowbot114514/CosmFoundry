# CF25R 变径连接器

![三款变径连接器同尺度预览](CF25R_Adapters.png)

| 目录 ID | 下端直径 m | 上端直径 m | 高度 m | 干质量 kg | 三角面 |
|---|---:|---:|---:|---:|---:|
| adapter_s | 1.25 | 0.625 | 1.40 | 60 | 17976 |
| adapter | 2.50 | 1.25 | 1.20 | 300 | 22340 |
| adapter_l | 3.75 | 2.50 | 1.60 | 450 | 27080 |

VAB 的 Structure 分类复用原 ID。局部 +Z 对应小端，−Z 对应大端，两个轴向节点位于 ±半高。侧挂半径按中截面计算。轴向尺寸作为节点元数据保存，仍允许自定义尺寸混装。此类部件承担刚性连接，需要主动分离时应额外安装分离器。

外观由内筒、加强环、纵向加强筋、分瓣面板、上下法兰、检修盖和标识带组成。每个同名目录保留 .blend 分件、米制 GLB、归一化 FBX、PNG 和统计文件。运行 Blender 5.2 的 build_adapters_real.py 和 render_adapters.py，参数同 [固定翼面](FINS.md)。UE 导入时将 COSM_FINS_ONLY 改为 COSM_ADAPTERS_ONLY。定向导入重用已有材质，不改写其他部件。

## 物理与验收

- 质量不由材质或网格估算。按目录质量均匀填充圆台，沿 Z 积分圆盘，计算偏向大端的质心和绕质心的主惯量。视觉中孔不允许穿越。切换低细节网格也使用相同物理参数。
- 地表解析接触和 Chaos 使用两圈各 32 个采样点。CosmVessel 私有依赖 ProceduralMeshComponent，为每件连接器创建单独的凸包并焊到已有刚体，按正多边形圆台体积设置密度。姿态切换与地面间隙估计使用连续圆台支撑函数。飞行器间的既有粗碰撞检测未替换。
- 气动取梯形侧投影及其形心。轴向遮挡保留最大单件遮挡近似，小攻角截面变化项受上下端面积差约束。沿用目录阻力系数，未进行 CFD 标定。
- [Aero Lab](../../Docs/Design/AERO_LAB.md) 的 TEST ADAPTERS 使用相同目录和求解器。相关测试为 CosmFoundry.Part.CF25R、CosmFoundry.AeroLab.ReducerPhysics、CosmFoundry.Flight.RigidBody.AdapterCompound 与 CosmFoundry.Rendered.AeroLab。
