# CF25 参考资料矩阵

> 状态：骨架已建（2026-12-24）  
> 说明：本轮会话网络检索/抓取不可用；当前工作区与本机常用下载目录中没有找到下列 NASA / AIAA / 厂商 PDF 原件。本表记录“要拿它核对什么”，拿到原文后补图号、页码与实测尺寸。  
> 许可提醒：下列 PDF、用户手册、论文与照片均为公开技术资料，不等同于开放硬件许可；只提取尺寸、连接关系与机构原理，不复制图纸或 CAD，不生成可制造文件。

## 1. 证据等级

| 等级 | 含义 | 使用方式 |
|---|---|---|
| A | 有公开工程图/尺寸表 | 关键尺寸可直接引用并标注来源 |
| B | 有公开实物照片、论文结构图、NASA 说明 | 按比例重建机构与外形，标注“工程重建” |
| C | 只有功能描述、循环分类或气动研究 | 仅控制拓扑/外形语言，不声称真实尺寸 |

## 2. 分离系统（M1 优先级最高）

| 资料 | 关键内容 | 用于模型 | 要提取/核对 | 状态 |
|---|---|---|---|---|
| Taurus User's Guide – Section 5 Payload Interfaces（Fig 5-7 分离环总成、5-8 接口法兰尺寸、5-9 周向布置、5-10 承载能力） | 真实运载火箭 Marman 分离环、法兰几何、周向布置、承载 | `decoupler_m`、`cfp-000015/29`（X5/X6 clamp band）、`cfp-000002/022/036`（PAF） | 接口环锥面角度、夹带宽度、夹块数量/间距、弹簧数量、捕获器布置、法兰螺栓圈 | 待获取 PDF；已用于 `decoupler_m` 的首版机构布局（B 级） |
| Qwksep Sub 24-Inch Low-Profile Separation System（AIAA） | 低矮型铝合金接口环、Marman Band、Clamp Shoes、CBOD、分离弹簧、Catchers、Separation Connectors | `decoupler_m` 机构细化；打开状态 | CBOD 内部原理、低矮环高度、弹簧/捕获器集成方式 | 待获取；当前 `decoupler_m` 的 CBOD（面板+飞轮+双张力螺栓+止动销）为 B 级工程重建 |
| Delta IV Payload Separation System（Delta IV Launch Services User's Guide） | Clampband Set、CBOD、Release Bolts、Flywheel、Restraining Pin、Separation Springs、Catchers；支持复位验收 | `decoupler_m` CBOD、`cfp-000015/29` | 飞轮/止动销/释放螺栓的相对位置与运动顺序 | 待获取；`mechanisms.json` 的 6 步释放序列为设计推演 |
| NASA SLS Frangible Joint（NASA 图片/说明） | Frangible Joint Ring、Frangible Elements、Pneumatic Actuation、Separation Pistons、上下接口 | `cfp-000001`（X3 易断环）、`cfp-000016/30`（X5/X6） | 环形截面、断裂元件分度、起爆/气动管路、推离活塞位置 | 待获取；仅在注册表预留 ID |
| NASA/TM-1998-206621/REV1 NASA Payload Adapter and Separation System Engineering Report | Payload Adapter、Shear Plate、Separation Stud、Stud Catcher、Shear Cone、Separation Spring、六点节点 | `cfp-000003` 六点式载荷分离接口；`cfp-000002` PAF | 六点节点布置、剪切锥/螺柱/捕获器截面、弹簧位置 | 待获取；当前仅预留 ID |
| NASA State-of-the-Art Small Spacecraft Technology / Proton Mission Planners Guide（1194AX） | C-Adapter、Payload Adapter、Separation Ring、ESPA、Secondary Payload Adapter、Lightband / Marman 分类 | `PAY`/`SEP` 族长期分类；后续 ESPA | 标准化接口尺寸、ESPA 环结构、1194AX 夹带系统 | 待获取；暂未建模型 |
| MIT Rocket Engine 循环分类资料 | 燃气发生器、分级燃烧、全流量分级燃烧、膨胀/抽气循环 | C1–C5 分类与管路/泵组拓扑 | 循环区分特征、涡轮排气去向 | 待获取；见 `ENGINE_ARCHETYPES.md` |

## 3. 整流罩与气动结构

| 资料 | 关键内容 | 用于模型 | 要提取/核对 | 状态 |
|---|---|---|---|---|
| Testing Orion's Fairing Separation System（NASA 技术论文） | Fairing Spring Assembly、Pyramidal Separation Mechanism、Forward Seal System、组件/系统级分离试验 | `fairing_s/m/xl`（M1 `fairing_m`） | 分离弹簧组件、铰链/金字塔机构、前部密封、两瓣分离运动 | 待获取；`fairing_m` 为 M1 第 5 件 |
| Surveyor/Centaur Nose Fairing Engineering Documentation | Nose Cone、Barrel、Skirt、Thermal Bulkhead、Venting Duct、Split Line、Hinge Fittings、Separation System | `fairing_m` 内部结构、通风、热隔板 | 分瓣线、铰链、通风管、热隔板、裙部连接 | 待获取 |
| NASA Launch Vehicle Nose Shroud Optimization；NASA TN-D-3755 | Saturn V 外形、头锥角度、双锥/卵形型线、超声速气动 | `nose_cone_s/std/l/xl`（M1 `nose_cone_l`） | 型线方程/角度、长细比、过渡段 | 待获取；首版 M1 用参数化卵形/切线卵形并标注 B 级 |
| NASA Payload Fairing and Launch Vehicle Configuration | 整流罩外形、头锥、圆柱筒段、载荷包络、PAF 接口 | `fairing_*`、包络与接口 | 包络长度/直径、分离面位置 | 待获取 |
| Atlas/Centaur Launch Vehicle Configurations（NASA KSC Engineering KSC-2011-077） | Interstage Adapter、Conical/Cylindrical Interstage、Forward/Aft Adapter、Thrust Structure、Aft Transition/Heat Shield、Equipment Interface Ring、5 m PLF Boat Tail | `cfp-000004` 级间、`cfp-000005` 尾段、`cfp-000010` 设备环、X5 预留件 | 各构型直径/高度、尾段过渡角、推力结构与防热罩位置 | 待获取 |
| NASA 栅格舵气动研究资料 | 格栅舵气动特性、外框/格栅单元/铰链概念 | `cfp-000006`（X3 栅格舵）、X5/X6 预留 | 格栅单元长宽比、外框/铰链/作动器布置（无原始 CAD，按 B/C 级） | 无开放制造 CAD；只做工程重建 |
| OSHRockets 零件库（ZIP，含 STEP/STL 与使用说明） | FinCan、Nosecone、Fin Aligner、固定翼面与连接结构 | 固定翼面/根部连接参考 | 翼型、根部连接、打印/制造拆分（需核对 LICENSE） | 待下载核对许可；模型火箭级，不代表轨道级设计 |
| OpenVSP（NASA 开源） | 参数化机体、锥/柱段、翼面、尾段；STEP/IGES/STL 导出 | 头锥/整流罩型线校核 | 型线方程、面积/体积/型阻对比 | 可选校核工具；主建模仍用 Blender 脚本 |

## 4. 发动机六类参考资料

| 优先级 | 资料 | 用于 | 要核对 | 状态 |
|---|---|---|---|---|
| P0 | NASA RS-25 发动机部件分解图 | `cfp-000040` Aurora（C4）、`engine_aether` | 泵、预燃室、热气腔、喷注器、喷管、作动筒的层级和相对位置 | 待获取 |
| P0 | NASA SLS 发动机安装及整箭布局 | Aurora、Aether、X4 尾段/级间 | 发动机在推力结构中的安装、TVC 作动筒位置、发动机段间隙 | 待获取 |
| P0 | RS-25 推进系统结构与循环示意 | C4、C2 管路拓扑 | 补燃回路走向、哪些管路必须外露、哪些被包覆 | 待获取 |
| P0 | MIT Rocket Engine 循环分类资料 | C1–C5 分类边界 | GG / staged / FFSC / expander 区分，防止 C3 画成 C2 | 待获取 |
| P1 | Merlin 1D 公开资料 | `engine_reliant`（C1）、`engine_mite`/`engine_spark` | 单轴泵、燃气发生器排气管、喷管环、集群安装 | 待收集 |
| P1 | RD-180 / YF-100 公开资料 | `engine_forge`（C2，M1）、`engine_mainsail`、`engine_heavy` | 单室/双室补燃、富氧热燃气导管、热交换器、阀组 | 待收集；`engine_forge` 首版已按 YF-100 类单室富氧补燃完成 B 级工程重建（Art/CF25R/engine_forge） |
| P1 | Raptor 3 公开资料 | `cfp-000039` Kiln（C3） | 一体化动力头、最少外露管路、阀块/传感器集成度 | 待收集 |
| P1 | RL10B-2 公开资料 | `engine_terrier/kestrel/vac_m/vac_xl`（C5） | 延伸喷管分界、支撑杆、碳-碳延伸段 | 待收集 |
| P1 | P120C 公开资料 | `cfp-000041` Monolith（C6）、`srb_hammer/kickback` | 圆柱壳体分段、前后裙、点火器、柔性喷管、TVC | 待收集 |

## 5. 当前已用的测量/假设

- `decoupler_m` 首版按原 CF25 包络（2.5 × 0.8 m）建立，第 2 版按要求收矮为 2.5 × 0.45 m；仍为 B 级机构理解，**不是**按 Taurus/Qwksep 实测尺寸建模。
- 18 个夹块、8 个捕获器、4 个弹簧、2 根张力螺栓、3 个导向销为满足 2.5 m 级机构比例的设计选择，不是厂商真实件号配置。
- 分离顺序（拔止动销 → 释放张力螺栓 → 飞轮转动 → 夹带张开并被捕获 → 弹簧推出 → 脐带断开）为工程推演，待 Qwksep/Delta IV 资料核对后固化。
- 发动机六类的尺寸/推力/比冲保持目录现有数值或仅占位；`Kiln`、`Aurora`、`Monolith` 进入目录前必须补数值与测试。

## 6. 乘员舱构型资料（2026-12-25 联网检索）

用于 `pod_mk2` 宽肩钝锥 + 前舱比例的公开资料：

| 资料 | 关键数据/结论 | 链接 |
|---|---|---|
| ESA《Orion blueprint》（2026-01-30 更新） | Orion 整船与乘员舱多视图尺寸图；CM 为宽肩、上部加宽的钝头体 | https://www.esa.int/media/orion-blueprint |
| NASA NTRS《Orion Crew Module Aerodynamic Testing》（2011） | Orion CM 约 5.0 m 直径、3.3 m 长；球冠防热大底过渡到约 32.5° 锥形背壳，顶部由对接机构截断；IDAT 背壳角加宽 2.5° | https://ntrs.nasa.gov/api/citations/20110013613/downloads/20110013613.pdf |
| NASA NTRS《Development of the Orion Crew Module Static Aerodynamic Database》（2011） | 名义 Orion CM 基于 Apollo 构型放大；32.5° 背壳角、顶部截断；含尺寸化 OML 图（Figure 3/4） | https://ntrs.nasa.gov/api/citations/20110013645/downloads/20110013645.pdf |
| NASA《Orion By The Numbers》/ Artemis Reference Guide | CM 高度 3.3 m、直径 5.0 m、4 人 | https://www.nasa.gov/wp-content/uploads/2026/01/orion-by-the-numbers-2026b.pdf |
| Apollo Command Module 资料（NASA / Apollo News Reference / apollosaturn 图纸索引） | 底部 3.9 m、高约 3.2–3.5 m 的截断钝锥；前舱/对接机构截断 | https://www.apollosaturn.com/Website/Command-Module-Diagrams/ |
| NASA NTRS《Testing of the Crew Exploration Vehicle in NASA Langley's Unitary Plan Wind Tunnel》 | CEV 直径 5.0 m、长 3.3 m、背壳角 32.5°、防热大底球半径 6.0 m | https://ntrs.nasa.gov/api/citations/20070003491/downloads/20070003491.pdf |

应用方式：`pod_mk2` 在 2.5 × 2.6 m 目录包络内采用“短钝锥（底 r=1.175 → 肩 r=0.680，z=0.640）+ 圆肩 + 0.62 m 半径短前舱（z=0.790…1.020）+ 加宽对接环”，避免细长尖锥和过长的筒段。NASA NTRS 直链在工具中返回 403，未能直接下载 PDF；数据来自检索摘要与 ESA 可访问蓝图。
