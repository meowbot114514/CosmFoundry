# CosmFoundry 当前物理公式总览

> 依据当前源码（2026-12-30，`E:\uep\CosmFoundry-DocsMain`）整理，供文档/演示直接渲染使用。  
> 约定：时间单位 s，长度 m，质量 kg，力 N，力矩 N·m；速度 m/s，角速度 rad/s；所有状态量在可能处使用 double。向量以粗体表示，\(\hat{\mathbf z}\) 为参考系 \(+Z\)。  
> 气动/热力中的经验查表（锥体前阻、球/立方体 \(C_D(M)\)、球面帽、飞机升力斜率等）只给出公式结构与参数含义，完整表格见对应源码。

## 目录

1. [仿真时间、坐标系与 PQS 局部精密层](#1-仿真时间坐标系与-pqs-局部精密层)
2. [轨道力学](#2-轨道力学)
3. [大气与热环境](#3-大气与热环境)
4. [空气动力学](#4-空气动力学)
5. [推进、RCS 与执行机构](#5-推进rcs-与执行机构)
6. [质量、惯量与刚体动力学](#6-质量惯量与刚体动力学)
7. [姿态控制](#7-姿态控制)
8. [接触、约束与地形物理层](#8-接触约束与地形物理层)
9. [起落架、降落伞、结构与损伤](#9-起落架降落伞结构与损伤)
10. [主要源码索引](#10-主要源码索引)

---

## 1. 仿真时间、坐标系与 PQS 局部精密层

### 1.1 宇宙时与 warp

有效时间倍率：

\[
r_{\mathrm{eff}} =
\begin{cases}
1, & \text{locked warp} \\
\operatorname{clamp}\!\left(\min(r_{\mathrm{req}}, r_{\mathrm{cap}}), 0.1, 10^5\right), & \text{otherwise}
\end{cases}
\]

每帧先把真实帧时间按有效倍率加入待处理积压：

\[
P \leftarrow P + \Delta t_{\mathrm{real}}\, r_{\mathrm{eff}}
\]

真实帧时间先做有限性与非负清洗 \(\Delta t_{\mathrm{real}}\ge0\)。单帧宇宙时步长受 8000 s 上限、以及最近待触发事件时间 \(t_{\mathrm{event}}\) 截断：

\[
\Delta t_{\mathrm{universe}} = \min(P,\, 8000,\, t_{\mathrm{event}} - t)
\]

\[
t \leftarrow \begin{cases}
t_{\mathrm{event}}, & t < t_{\mathrm{event}} \le t_{\mathrm{universe}} \\[1mm]
t + \Delta t_{\mathrm{universe}}, & \text{otherwise}
\end{cases}
\qquad
P \leftarrow \max(0,\, P - \Delta t_{\mathrm{universe}})
\]

事件触发时时钟直接落在精确的 \(t_{\mathrm{event}}\)（不再用 `Start + (Event - Start)` 重构，以免舍入越过事件）。目标 warp（节点/地图事件/转移窗口）与轨道器大气边界都注册共享时钟事件。有效倍率下降（手动降档、安全 cap 下降）时取消旧倍率下积累的积压：

\[
\text{if } r_{\mathrm{eff}} < r_{\mathrm{eff,prev}}:\quad
C_{\mathrm{cancel}} \leftarrow C_{\mathrm{cancel}} + P,\quad P \leftarrow 0
\]

轨道器（rails）的自动变速安全 cap：当轨道近心点低于安全高度、但当前高度不低于安全高度时，用二体开普勒方程求到下一个**入轨方向**安全边界半径 \(R_{\mathrm{surf}}+H_{\mathrm{safe}}\) 的剩余时间 \(T_{\mathrm{boundary}}\)，并按 0.5 s 时间常数线性降速：

\[
r_{\mathrm{cap}} =
\begin{cases}
\operatorname{clamp}\!\left(\dfrac{T_{\mathrm{boundary}}}{0.5},\;
r_{\mathrm{atm}},\; r_{\mathrm{space}}\right), & T_{\mathrm{boundary}}>0 \\[2mm]
r_{\mathrm{atm}}, & \text{近似失败或已进入安全缓冲}
\end{cases}
\]

对外向逃逸双曲线（已过近心点且径向速度向外）不存在再入，直接使用 \(r_{\mathrm{space}}\)。每艘在轨飞船还在实际退出 rails 的大气边界 \(R_{\mathrm{surf}}+\max(H_{\mathrm{atm}},0)+H_{\mathrm{leave}}-10\,\mathrm m\) 注册时钟事件，保证再大的帧长也不会越过大气入口；到达后切回手动并将 warp 归零。手动状态下高于安全高度的安全 cap 仍保持 \(\min(r_{\mathrm{atm}},r_{\mathrm{space}})\)，直到飞船真正切入 rails，避免手动积分器吃到 rails 级时间步。

手动飞行的固定步长时钟：`StepSec = 1/120 s`，单帧输入最多 0.5 s，最多追赶 60 步，剩余相位：

\[
n_{\mathrm{steps}} = \operatorname{clamp}\!\left(\left\lfloor \frac{A + 10^{-9}}{h} \right\rfloor, 0, 60\right), \qquad
A \leftarrow A - n_{\mathrm{steps}} h, \qquad \alpha = \operatorname{clamp}\!\left(\frac{A}{h},0,1\right)
\]

### 1.2 行星自转与表面速度

自转周期 \(T\)（\(T<1\) s 视为静止）、轴倾角 \(\varepsilon\)（绕局部 \(+X\) 旋转）：

\[
\mathbf q_{\mathrm{spin}}(t) = \operatorname{Rot}\!\left(\hat{\mathbf z},\, 2\pi \operatorname{frac}\frac{t}{T}\right), \qquad
\mathbf q_{\mathrm{tilt}} = \operatorname{Rot}(\hat{\mathbf x},\varepsilon)
\]

\[
\mathbf q_{\mathrm{body}}(t) = \mathbf q_{\mathrm{tilt}}\mathbf q_{\mathrm{spin}}(t)
\]

角速度矢量：

\[
\boldsymbol\omega = \left(\mathbf q_{\mathrm{tilt}}\hat{\mathbf z}\right)\frac{2\pi}{T}, \qquad
\mathbf v_{\mathrm{surf}}(\mathbf r) = \boldsymbol\omega \times (\mathbf r - \mathbf r_{\mathrm{body}})
\]

体固连坐标：

\[
\mathbf r_{\mathrm{bodyfixed}} = \mathbf q_{\mathrm{body}}^{-1}(\mathbf r_{\mathrm{universe}} - \mathbf r_{\mathrm{body}})
\]

### 1.3 浮动原点与 frame drag

宇宙坐标系与 UE 世界坐标（cm）：

\[
\mathbf x_{\mathrm{world,cm}} = 100(\mathbf r_{\mathrm{universe}} - \mathbf O), \qquad
\mathbf r_{\mathrm{universe}} = \mathbf O + \frac{\mathbf x_{\mathrm{world,cm}}}{100}
\]

frame drag 的闭式原点：

\[
\mathbf O(t) = \mathbf P_{\mathrm{body}}(t) + \mathbf R(t)\mathbf C_{\mathrm{rot}} + \mathbf C_{\mathrm{inert}}
\]

其中 \(\mathbf R(t)\) 为锚定天体的体固连到宇宙旋转；捕获偏移时先算

\[
\boldsymbol\delta = \mathbf R^{-1}\left(\mathbf O - \mathbf P_{\mathrm{body}}\right)
\]

\[
\mathbf C_{\mathrm{rot}} =
\begin{cases}
\mathbf 0, & L \le 0 \text{ or } \|\boldsymbol\delta\| \le 0 \\
\boldsymbol\delta, & 0 < \|\boldsymbol\delta\| \le L \\
L\,\dfrac{\boldsymbol\delta}{\|\boldsymbol\delta\|}, & \|\boldsymbol\delta\| > L > 0
\end{cases}
,\qquad
\mathbf C_{\mathrm{inert}} = (\mathbf O - \mathbf P_{\mathrm{body}}) - \mathbf R\mathbf C_{\mathrm{rot}}
\]

近地共转杠杆臂上限（\(R_{\mathrm{surf}}\) 为天体半径，\(H_{\mathrm{atm}}\) 为大气顶高度）：

\[
L = R_{\mathrm{surf}} + \max(H_{\mathrm{atm}},\, 50\,\mathrm{km}) + 25\,\mathrm{km}
\]

旋转关闭时 \(\mathbf R\) 保持捕获时的冻结四元数；轨道/高空处 \(L=0\)，退化为平移拖拽。锚定天体切换或输入旋转跳变 \(>5^\circ\)/帧时重新捕获偏移。

### 1.4 PQS 局部坐标与地形高度

程序化地形高度（对行星局部单位方向 \(\mathbf d\)）：

\[
H(\mathbf d) = \sum_l \left[ A_l\, s_l(\mathbf P_l) + B_l \right]
\]

\[
\mathbf P_l = f_l\mathbf d + w_l\left(n_{x}, n_{y}, n_{z}\right)
\]

其中 \(f_l,A_l,B_l,w_l\) 为第 \(l\) 层频率、振幅、基准偏移、域扭曲强度；\(n_{x,y,z}\) 为偏移坐标上的 3D Simplex 噪声（仅当 \(w_l>0\)）。分形层：

\[
s_{\mathrm{FBM}}(\mathbf P) = \operatorname{clamp}\!\left(
\frac{\sum_{o=0}^{O-1} G^{o}\, \mathrm{Simplex}\!\left(\mathbf P L^{o}\right)}
{\sum_{o=0}^{O-1} G^{o}}, -1, 1\right)
\]

\[
s_{\mathrm{Ridged}} = 2\,\mathrm{Ridged}_3(\mathbf P)-1,\qquad
s_{\mathrm{Billow}} = 2\,\mathrm{Billow}_3(\mathbf P)-1
\]

另有 `Constant`、`Crater`、`LunarCrater` 层（月坑使用简单/复杂坑形态、中央峰、阶地、溅射毯与多尺度坑带）。地表半径与符号距离：

\[
r_{\mathrm{surf}}(\mathbf d) = \mathbf d\left(R_{\mathrm{datum}} + H(\mathbf d)\right)
\]

\[
\rho_{\mathrm{terrain}}(\mathbf r) = R_{\mathrm{datum}} + H(\mathbf r/\|\mathbf r\|) - \|\mathbf r\|
\]

PQS 水面时渲染高度取 \(H_{\mathrm{render}}=\max(H_{\mathrm{sea}}, H)\)。每个 chunk 以体固连中心 \(\mathbf C_{\mathrm{body}}=\mathbf r_{\mathrm{surf}}(\mathbf d_c)\) 为原点存储顶点：

\[
\mathbf v_{\mathrm{local,cm}} = 100\left(\mathbf r_{\mathrm{surf}}(\mathbf d_v) - \mathbf C_{\mathrm{body}}\right)
\]

视觉网格与碰撞 twin 使用**同一份**顶点/三角形（碰撞侧翻转 wind 以匹配 ProceduralMeshComponent 法线约定）；碰撞 twin 的组件位姿由行星变换同步：

\[
\mathbf x_{\mathrm{collision}} = \mathbf T_{\mathrm{planet}}(\mathbf C_{\mathrm{body}}), \qquad
\mathbf q_{\mathrm{collision}} = \mathbf q_{\mathrm{planet}}
\]

### 1.5 近地 Chaos 桥的 frame 项

设锚定天体角速度 \(\boldsymbol\omega_a\)、共转偏移 \(\mathbf A=\mathbf R\mathbf C_{\mathrm{rot}}\)、锚定天体与飞船参考天体中心速度差 \(\Delta\mathbf v_b=\mathbf v_a-\mathbf v_{\mathrm{manual}}\)：

\[
\mathbf v_{\mathrm{frame}} = \Delta\mathbf v_b + \boldsymbol\omega_a\times\mathbf A
\]

\[
\mathbf a_{\mathrm{fict}} = -\boldsymbol\omega_a\times(\boldsymbol\omega_a\times\mathbf A)
\]

Chaos 世界速度与飞船惯性系速度换算：

\[
\mathbf v_{\mathrm{world}} = \mathbf v_{\mathrm{manual,COM}} - \mathbf v_{\mathrm{frame}}
\]

\[
\mathbf v_{\mathrm{manual}} = \mathbf v_{\mathrm{world}} + \mathbf v_{\mathrm{frame}}
\]

帧映射跳变（脚本重锚、VAB、自动 rebase）时的刚体修正及速度修正：

\[
\Delta\mathbf x_{\mathrm{corr}} = -100\left[
\left(\Delta\mathbf O - \Delta\mathbf P_{\mathrm{manual}}\right)
- \left(\Delta\mathbf A_{\mathrm{normal}} + \Delta\mathbf v_b\,\Delta t\right)
\right] - \Delta\mathbf x_{\mathrm{engine}}
\]

\[
\Delta\mathbf v = \boldsymbol\omega_a\times\left(\mathbf A_{\mathrm{expected}} - \mathbf A_{\mathrm{now}}\right)
\]

其中 \(\mathbf A_{\mathrm{expected}}=\mathbf q_{\mathrm{step}}\mathbf A_{\mathrm{prev}}\) 为正常自转后的预期偏移，\(\mathbf A_{\mathrm{now}}\) 为重新捕获后的偏移；\(\Delta\mathbf x_{\mathrm{engine}}\) 是引擎世界原点平移对 actor 造成的实际位移（代码中为 `-OriginDelta`，其中 `OriginDelta = World->OriginLocation - prev`）。

---

## 2. 轨道力学

当前模型：**单 SOI 二体开普勒解析传播 + 拼接圆锥（patched conics）+ 通用变量 Lambert 转移求解**。根天体固定在宇宙原点。

### 2.1 轨道根数与平均运动

根数：\(a\)（椭圆 \(>0\)，双曲 \(<0\)）、\(e\)、\(i\)、\(\Omega\)、\(\omega\)、历元 \(t_0\) 的 \(M_0\)；父天体引力参数 \(\mu=GM\)。

\[
\varepsilon = \frac{v^2}{2} - \frac{\mu}{r}
\]

\[
a = -\frac{\mu}{2\varepsilon},\qquad
n =
\begin{cases}
\sqrt{\mu/a^3}, & a>0 \\
\sqrt{\mu/|a|^3}, & a<0
\end{cases}
\]

\[
M_{\mathrm{ell}}(t) = \operatorname{wrap}_{2\pi}\!\left(M_0+n(t-t_0)\right)
\]

\[
M_{\mathrm{hyp}}(t) = M_0+n(t-t_0)
\]

### 2.2 椭圆与双曲开普勒方程

椭圆（\(a>0,e<1\)）：

\[
E - e\sin E = M,\qquad b=a\sqrt{1-e^2}
\]

\[
X = a(\cos E-e),\qquad Y=b\sin E
\]

\[
\dot E = \frac{n}{1-e\cos E},\qquad
V_x = -a\sin E\,\dot E,\qquad V_y=b\cos E\,\dot E
\]

双曲（\(a<0,e>1\)）：

\[
e\sinh H - H = M,\qquad b=-a\sqrt{e^2-1}=|a|\sqrt{e^2-1}
\]

\[
X = a(\cosh H-e),\qquad Y=b\sinh H
\]

\[
\dot H = \frac{n}{e\cosh H-1},\qquad
V_x=a\sinh H\,\dot H,\qquad V_y=b\cosh H\,\dot H
\]

两者均在近焦点系给出 \(\mathbf r_{pf}=(X,Y,0)\)、\(\mathbf v_{pf}=(V_x,V_y,0)\)。

### 2.3 轨道面旋转与父子链

\[
\mathbf Q = R_z(\Omega)\,R_x(i)\,R_z(\omega)
\]

\[
\mathbf r_{\mathrm{rel}} = \mathbf Q\,\mathbf r_{pf},\qquad
\mathbf v_{\mathrm{rel}} = \mathbf Q\,\mathbf v_{pf}
\]

父链递归：

\[
\mathbf r_{\mathrm{root}}=\mathbf v_{\mathrm{root}}=0
\]

\[
\mathbf r_i(t)=\mathbf r_{\mathrm{parent}}(t)+\mathbf r_{\mathrm{rel},i}(t),\qquad
\mathbf v_i(t)=\mathbf v_{\mathrm{parent}}(t)+\mathbf v_{\mathrm{rel},i}(t)
\]

可选 `cosm.EquatorFrame=1`：在父天体相对状态上左乘父天体恒定轴倾角旋转 \(\operatorname{Tilt}(\varepsilon_{\mathrm{parent}})\)（不含自转相位）。

### 2.4 SOI 与引力

对有表面的子天体默认：

\[
R_{\mathrm{SOI}} = a\left(\frac{\mu_{\mathrm{body}}}{\mu_{\mathrm{parent}}}\right)^{0.4}
\]

配置覆盖优先；无有效父级参数时回退 \(50R_{\mathrm{surface}}\)；根天体 \(R_{\mathrm{SOI}}=10^{13}\,\mathrm m\)。

SOI 选择：从根开始，在包含该点的子 SOI 中选择最小半径并逐层下降，直到没有更小的子 SOI 命中：

\[
\|\mathbf r-\mathbf r_{\mathrm{body}}\|<R_{\mathrm{SOI}}
\]

引力只取当前最深 SOI 天体：

\[
\mathbf g(\mathbf r) = \frac{\mathbf r_{\mathrm{body}}-\mathbf r}{\|\mathbf r_{\mathrm{body}}-\mathbf r\|^3}\,\mu_{\mathrm{SOI}}
\]

### 2.5 状态向量 → 轨道根数

\[
\mathbf h=\mathbf r\times\mathbf v,\qquad
\mathbf e=\frac{\mathbf v\times\mathbf h}{\mu}-\frac{\mathbf r}{r},\qquad
e=\|\mathbf e\|
\]

\[
i=\arccos\!\left(\frac{h_z}{|\mathbf h|}\right),\qquad
\mathbf n=\hat{\mathbf z}\times\mathbf h,\qquad
\Omega=\operatorname{atan2}(n_y,n_x)
\]

\[
\omega = \arccos\!\left(\frac{\mathbf n\cdot\mathbf e}{|\mathbf n|\,e}\right),\quad
\operatorname{sign}\omega=\operatorname{sign}\left((\mathbf n\times\mathbf e)\cdot\mathbf h\right)
\]

椭圆：

\[
\nu = \arccos\!\left(\frac{\mathbf e\cdot\mathbf r}{e r}\right),\quad
\operatorname{sign}\nu=\operatorname{sign}(\mathbf r\cdot\mathbf v)
\]

\[
E = \operatorname{atan2}\!\left(\sqrt{1-e^2}\sin\nu,\, e+\cos\nu\right),\qquad
M=\operatorname{wrap}_{2\pi}(E-e\sin E)
\]

双曲（\(\nu\) 取 \((-π,π)\) 有符号角）：

\[
\sinh H = \frac{\sqrt{e^2-1}\sin\nu}{1+e\cos\nu},\qquad
H=\operatorname{asinh}(\sinh H),\qquad
M=e\sinh H - H
\]

边界：\(r<1\)、\(|\mathbf h|<10^{-6}\)、\(|\varepsilon|<10^{-9}\)（抛物线近似）、\(e\) 与椭圆/双曲分支不匹配时拒绝。圆轨道 \(e\le10^{-7}\) 时令 \(\omega=0\)，用相对升交点（无节点时 \(+X\)）的纬度幅角保留相位；赤道/逆行有专门符号处理。

### 2.6 Lambert 转移与遭遇窗口

Stumpff 函数：

\[
C(z)=
\begin{cases}
\dfrac{1-\cos\sqrt z}{z}, & z>10^{-6} \\[2mm]
\dfrac{\cosh\sqrt{-z}-1}{-z}, & z<-10^{-6} \\[2mm]
\dfrac12-\dfrac{z}{24}+\dfrac{z^2}{720}, & |z|\le10^{-6}
\end{cases}
\]

\[
S(z)=
\begin{cases}
\dfrac{\sqrt z-\sin\sqrt z}{(\sqrt z)^3}, & z>10^{-6} \\[2mm]
\dfrac{\sinh\sqrt{-z}-\sqrt{-z}}{(\sqrt{-z})^3}, & z<-10^{-6} \\[2mm]
\dfrac16-\dfrac{z}{120}+\dfrac{z^2}{5040}, & |z|\le10^{-6}
\end{cases}
\]

\[
A = \sin\Delta\theta\sqrt{\frac{r_1 r_2}{1-\cos\Delta\theta}}
\]

\[
y(z)=r_1+r_2 + A\frac{zS(z)-1}{\sqrt{C(z)}},\qquad
\chi(z)=\sqrt{\frac{y}{C}}
\]

\[
\Delta t(z) = \frac{\chi^3 S(z)+A\sqrt{y(z)}}{\sqrt{\mu}}
\]

在 \([ -4\pi^2,\,4\pi^2-0.5 ]\) 上用 120 次二分求 \(z\) 使 \(\Delta t(z)=\Delta t\)。随后：

\[
f=1-\frac{y}{r_1},\qquad
g=A\sqrt{\frac{y}{\mu}},\qquad
\dot g=1-\frac{y}{r_2}
\]

\[
\mathbf v_1=\frac{\mathbf r_2-f\mathbf r_1}{g},\qquad
\mathbf v_2=\frac{\dot g\,\mathbf r_2-\mathbf r_1}{g}
\]

限制：\(\Delta t>1\) s；共线几何（\(|\sin\Delta\theta|<10^{-3}\) 或 \(1-\cos\Delta\theta<10^{-9}\)）拒绝；仅单圈解；残差大于 \(\max(10^{-4}\Delta t,1\,\mathrm s)\) 判定失败。

遭遇窗口的转移角分支：

\[
\Delta\theta=\operatorname{atan2}\!\left(\|\mathbf u\times\mathbf v\|,\,\mathbf u\cdot\mathbf v\right)
\]

\[
(\mathbf u\times\mathbf v)\cdot\mathbf n_{\mathrm{origin}}<0
\;\Rightarrow\; \Delta\theta \leftarrow 2\pi-\Delta\theta
\]

转移代价中的停泊轨道速度增量模型（停车轨道圆速度 \(v_c\)，出发/到达所需速度与停泊速度差 \(\Delta v\)）：

\[
\Delta v_{\mathrm{park}} =
\sqrt{\Delta v^2 + 2v_c^2} - v_c
\]

搜索采用 24×16 初网格 + 3 轮 8×8 局部细化；要求转移轨道为椭圆且近心点：

\[
a(1-e)\ge r_{p,\min}
\]

---

## 3. 大气与热环境

### 3.1 大气剖面

输入：datum 高度 \(z\)、大气顶 \(H_{\mathrm{top}}\)、datum 密度 \(\rho_d\)、标高 \(H\)、海平面高度 \(S\)、海面温度 \(T_0\)。

有效范围与参数：

\[
T_0 \leftarrow \operatorname{clamp}(T_0,80,1500),\qquad
H\leftarrow\max(H,1),\qquad
S\leftarrow\operatorname{clamp}(S,0,\min(H_{\mathrm{top}},10H))
\]

\[
Z = \max(0,\,z-S)
\]

基准标定（\(R_{\mathrm{gas}}=287.05\)，\(g_0=9.80665\)）：

\[
H_{\mathrm{ref}}=\frac{R_{\mathrm{gas}}\cdot288.15}{9.80665}=8434.425\,\mathrm m
\]

\[
\Lambda = \frac{T_0}{H}\frac{H_{\mathrm{ref}}}{288.15},\qquad
L_t=0.0065\Lambda,\quad L_w=0.0015\Lambda,\quad L_c=0.0020\Lambda
\]

\[
Z_{\mathrm{tp}}=\min\!\left(1.25H,\frac{0.28T_0}{L_t}\right),\quad
Z_{\mathrm{cold}}=2.2H,\quad Z_{\mathrm{warm}}=5.5H
\]

\[
\Delta Z_{\mathrm{cold}}=\min\!\left(3H,\frac{0.125T_0}{L_c}\right),\qquad
Z_{\mathrm{end}}=Z_{\mathrm{warm}}+\Delta Z_{\mathrm{cold}}
\]

温度分段：

\[
T_1 = T_0 - L_t\min(Z,Z_{\mathrm{tp}})
\]

\[
T_2 = T_1 + L_w\operatorname{clamp}(Z-Z_{\mathrm{cold}},\,0,\,Z_{\mathrm{warm}}-Z_{\mathrm{cold}})
\]

\[
T_3 = T_2 - L_c\operatorname{clamp}(Z-Z_{\mathrm{warm}},\,0,\,\Delta Z_{\mathrm{cold}})
\]

压力柱积分：

\[
\mathrm{Col}=\frac{\ln(T_0/T_1)}{L_t}
+\frac{\operatorname{clamp}(Z-Z_{\mathrm{tp}},0,Z_{\mathrm{cold}}-Z_{\mathrm{tp}})}{T_1}
+\frac{\ln(T_2/T_1)}{L_w}
+\frac{\ln(T_2/T_3)}{L_c}
+\frac{\max(0,Z-Z_{\mathrm{end}})}{T_3}
\]

\[
F = \operatorname{smoothstep}\!\left(0,\,0.05H_{\mathrm{top}},\,H_{\mathrm{top}}-z\right)
\]

\[
p = \rho_d R_{\mathrm{gas}}T_0\,F\,
\exp\!\left[-\frac{\operatorname{clamp}(z,0,S)+T_0\,\mathrm{Col}}{H}\right]
\]

\[
\rho = \frac{p}{R_{\mathrm{gas}}T_3},\qquad
c_s = \sqrt{1.4\,R_{\mathrm{gas}}T_3}
\]

无大气（\(H_{\mathrm{top}}\le0\) 或密度/温度无效）返回真空零值。\(z\ge H_{\mathrm{top}}\) 也返回真空。

### 3.2 太阳与背景辐射

\[
f_{\mathrm{sky}} = \operatorname{smoothstep}(0,0.1,\rho)
\]

\[
T_{\mathrm{bg}} = \left[(1-f_{\mathrm{sky}})T_{\mathrm{space}}^4 + f_{\mathrm{sky}}\max(T_{\mathrm{space}},T_{\mathrm{air}})^4\right]^{1/4},\qquad T_{\mathrm{space}}=3\,\mathrm K
\]

太阳辐照：

\[
S = 1361\cdot\min\!\left(16,\left(\frac{r_{\mathrm{ref}}}{r}\right)^2\right)\cdot V_{\mathrm{ecl}}\cdot
\exp\!\left(-0.30\frac{\max(\rho,0)}{1.225}\right)
\]

\[
r_{\mathrm{ref}} = a_{\mathrm{Foundry1}}\quad(\text{default }6.1925\times10^9\,\mathrm m)
\]

日食遮挡（对每个遮挡天体计算，取最大遮挡率；\(d\) 为天体中心到“飞船→恒星”线段的最近距离，沿线段投影在 \(0\) 到恒星距离之间且 \(d<R\)）：

\[
f_{\mathrm{ecl}} = \operatorname{clamp}\!\left(\frac{R-d}{0.15R},0,1\right),\qquad
V_{\mathrm{ecl}}=1-\max_j f_{\mathrm{ecl},j}
\]

### 3.3 表面热平衡与烧蚀

每个部件是一个温度节点：蒙皮温度 \(T\)、可选内部节点 \(T_{\mathrm{core}}\)、蒙皮面热容 \(C_A\)（J/(m²·K)）、发射率 \(\epsilon\)（默认 0.82）、烧蚀剂初始质量 \(m_{\mathrm{abl}}\)、面积 \(A\)、极限温度 \(T_{\mathrm{lim}}\)。

气动加热：

\[
q_{\mathrm{scale}} = 1.83\times10^{-4}\sqrt{\rho}\,v^3
\]

\[
R_{\mathrm{eff}} = \max\!\left(0.12,\sqrt{A/\pi}\right),\qquad
q_{\mathrm{conv,inc}} = \frac{q_{\mathrm{scale}}}{\sqrt{R_{\mathrm{eff}}}}\cdot L_{\mathrm{load}}
\]

其中 \(L_{\mathrm{load}}=(0.15+0.85\,E(\hat{\mathbf u}))\) 为基础来流暴露，考虑前方防热盾投影遮蔽后：

\[
L_{\mathrm{load}} \leftarrow L_{\mathrm{load}}\,(1-0.97\,C_{\mathrm{cover}})
\]

\[
C_{\mathrm{cover}} = \max_j \left[ P_{j\rightarrow i}\; \operatorname{clamp}\!\left(\frac{m_{\mathrm{abl},j}^{\mathrm{left}}}{0.20\,m_{\mathrm{abl},j}^{\mathrm{init}}},0,1\right)\right]
\]

若被遮挡部件是朝向来流的防热盾；已烧穿或背朝来流的盾不提供保护，并把相应投影暴露给后方部件，即同时有：

\[
L_{\mathrm{load}} \leftarrow \max\!\left(L_{\mathrm{load}},\;\max_j P_{j\rightarrow i}(1-P_{\mathrm{protect},j})\right)
\]

防热盾烧蚀（迎风面才消耗，焓 \(H_{\mathrm{abl}}=3.5\times10^6\) J/kg，阈值 95 kW/m²）：

\[
\dot m_{\mathrm{abl}} =
\begin{cases}
\dfrac{\max(0,\,q_{\mathrm{conv,inc}}F_{\mathrm{face}}-95000)\,A}{H_{\mathrm{abl}}},
& m_{\mathrm{abl}}^{\mathrm{left}}>0 \\[2mm]
0, & \text{otherwise}
\end{cases}
\]

烧蚀消耗的能量不再加热蒙皮：

\[
q_{\mathrm{abs}} = q_{\mathrm{conv,inc}} - \frac{\dot m_{\mathrm{abl}} H_{\mathrm{abl}}}{A}
\]

太阳吸收（灰体、投影球/盘因子 \(1/4\)）：

\[
q_{\mathrm{solar}} = 0.25\,\epsilon\,S\,E(\hat{\mathbf u}_{\mathrm{sun}})
\]

对流换热系数与辐射：

\[
h_{\mathrm{conv}} = \sqrt{\rho}\left(10+0.012v\right)
\]

\[
h_{\mathrm{rad}} = \epsilon\sigma\left(T+T_{\mathrm{bg}}\right)\left(T^2+T_{\mathrm{bg}}^2\right)
\]

净热流与半隐式温度更新：

\[
q_{\mathrm{net}} = q_{\mathrm{abs}} + q_{\mathrm{solar}}
+ h_{\mathrm{conv}}(T_{\mathrm{air}}-T)
+ h_{\mathrm{rad}}(T_{\mathrm{bg}}-T)
\]

\[
\Delta T = \frac{q_{\mathrm{net}}}{C_A/\Delta t + h_{\mathrm{conv}} + h_{\mathrm{rad}}}
\]

\[
T_{\mathrm{new}} = \operatorname{clamp}\!\left(T+\Delta T,\,3,\,3000\right)\,\mathrm K
\]

内部节点与蒙皮耦合（有内部热容时，\(\Delta t\) 为步长）：

\[
C_{\mathrm{core,eff}} = C_{\mathrm{core}} + 2000\,m_{\mathrm{fuel}}
\]

\[
T_{\mathrm{core}}^* = T_{\mathrm{core}} + \frac{W_{\mathrm{internal}}+f_{\mathrm{engine}}W_{\mathrm{engine}}}{C_{\mathrm{core,eff}}}\Delta t
\]

\[
Q_{\mathrm{exch}} = \frac{G\Delta t\,(T_{\mathrm{core}}^*-T)}
{1+G\Delta t\left(\dfrac{1}{A C_A}+\dfrac{1}{C_{\mathrm{core,eff}}}\right)}
\]

\[
T_{\mathrm{core}}^{\mathrm{new}}=T_{\mathrm{core}}^*-\frac{Q_{\mathrm{exch}}}{C_{\mathrm{core,eff}}},\qquad
T \leftarrow T+\frac{Q_{\mathrm{exch}}}{A C_A}
\]

其中 \(G\) 为部件内部导热系数（W/K），\(f_{\mathrm{engine}}=\operatorname{clamp}(T_{\mathrm{thrust}}/T_{\mathrm{stage,max}},0,1)\)。

部件间导热（节点 \(i,j\)）：

\[
G_{ij} = \min(A_i,A_j)\cdot
\begin{cases}
0.4, & \text{brace}\\ 
3.0, & \text{weld}
\end{cases}
\]

\[
\dot T_i = \frac{G_{ij}}{A_i C_{A,i}}(T_j-T_i),\qquad
\dot T_j = \frac{G_{ij}}{A_j C_{A,j}}(T_i-T_j)
\]

长时间步使用对称限幅器，保证高次数值稳定且两端能量一致：

\[
s_{\mathrm{joint}} = \frac{1}{\max\!\left(1,\,2\max_i \dot T_{\mathrm{joint},i}\,\Delta t\right)}
\]

无空气、无日照、背景为深空时的精确辐射冷却：

\[
\frac{dT}{dt} = -\frac{3\epsilon\sigma}{C_A}T^3
\quad\Longrightarrow\quad
T(t) = \frac{T_0}{\left(1+\dfrac{3\epsilon\sigma}{C_A}T_0^3 t\right)^{1/3}}
\]

\[
T(t)\leftarrow\max(3\,\mathrm K, T(t))
\]

---

## 4. 空气动力学

### 4.1 局部来流、动压、马赫数与暴露面积

流场中心（飞船 COM）相对空气速度 \(\mathbf V\)，飞船相对共转空气的角速度 \(\boldsymbol\Omega_{\mathrm{rel}}=\boldsymbol\omega-\mathbf R^{-1}\boldsymbol\omega_{\mathrm{planet}}\)：

\[
\mathbf V_{\mathrm{local}}(\mathbf r) = \mathbf R^{-1}\mathbf V + \boldsymbol\Omega_{\mathrm{rel}}\times(\mathbf r-\mathbf c)
\]

\[
q = \frac12\rho v^2,\qquad M = \frac{v}{c_s}
\]

部件在自身局部轴的来流方向 \(\hat{\mathbf u}=\mathbf V_{\mathrm{local}}/\|\mathbf V_{\mathrm{local}}\|\)（代码记作 `D`），阻力方向 \(-\hat{\mathbf u}\)。

暴露面积函数（\(E^+_i,E^-_i\) 分别是部件沿 \(\pm X,\pm Y,\pm Z\) 轴的面可见比例）：

\[
E(\mathbf u) = u_x^2
\begin{cases}E_x^+&u_x\ge0\\E_x^-&u_x<0\end{cases}
+u_y^2
\begin{cases}E_y^+&u_y\ge0\\E_y^-&u_y<0\end{cases}
+u_z^2
\begin{cases}E_z^+&u_z\ge0\\E_z^-&u_z<0\end{cases}
\]

通用跨声速倍率（部分形状用独立表格）：

\[
M_{\mathrm{cd}}(M) = 1 + 0.95\,e^{-\left(\frac{M-1.15}{0.35}\right)^2}
+ 0.35\operatorname{clamp}\!\left(\frac{M-2}{3},0,1\right)
\]

### 4.2 机身/部件阻力与截面法向力

记 \(C'_{d,\mathrm{ax}}=C_{d,\mathrm{ax}}\,S_{\mathrm{drag}}\)，\(C'_{d,\mathrm{rev}}=C_{d,\mathrm{rev}}\,S_{\mathrm{drag}}\)，\(C'_{d,\mathrm{side}}=C_{d,\mathrm{side}}\,S_{\mathrm{drag}}\)（\(S_{\mathrm{drag}}=DragCoefficient/0.30\)）。

**球体**（独立 \(C_D^{\mathrm{sphere}}(M)\) 表，\(A_x,A_y,A_z\) 为三个投影椭圆面积）：

\[
A_{\mathrm{proj}} = \sqrt{(A_xu_x)^2+(A_yu_y)^2+(A_zu_z)^2}
\]

\[
\mathbf F_{\mathrm{sphere}} = -\hat{\mathbf u}\; q\,C_D^{\mathrm{sphere}}(M)\,
S_{\mathrm{drag}}\,A_{\mathrm{proj}}\,E(\mathbf R_{\mathrm{part}}\hat{\mathbf u})
\]

**一般轴对称机体**：

记沿当前来流方向的轴向暴露 \(E_{\mathrm{ax}}\)，前/后向系数：

\[
C_{\mathrm{ax}}(M)=
\begin{cases}
C_{df}(\alpha_c,M)\,S_{\mathrm{drag}}, & u_z\ge0,\ \text{sharp cone / frustum shoulder}\\
C_{d,\mathrm{ax}}\,M_{\mathrm{cd}}(M), & u_z\ge0,\ \text{other shapes}\\
C_{d,\mathrm{rev}}\,M_{\mathrm{cd}}(M), & u_z<0
\end{cases}
\]

其中尖锥半角 \(\alpha_c=\arctan(D/(2L))\)，\(C_{df}\) 使用 TN D-3088 查表（\(\alpha_c\in[10^\circ,50^\circ]\)、\(M\in[0,5]\) 双线性插值；\(C_{d,\mathrm{ax}},C_{d,\mathrm{rev}}\) 已含形状基准值与 \(S_{\mathrm{drag}}\)）。轴向阻力面积与力：

\[
C_{dA,\mathrm{ax}} = E_{\mathrm{ax}}\,A_{\mathrm{axial}}\,u_z^2\,C_{\mathrm{ax}}(M)
\]

\[
\mathbf F_{\mathrm{ax}} = -\hat{\mathbf u}\,q\,C_{dA,\mathrm{ax}}
\]

（\(A_{\mathrm{axial}}=\pi D^2/4\) 对圆形截面，否则为 \(D_xD_y\)）。

底部低压尾阻（仅当 \(u_z>0\) 且 \(S_{\mathrm{base}}>0\)）：

\[
C_{d,\mathrm{base}} = E_{\mathrm{base}}\,A_{\mathrm{ax}}\,u_z^2\,
C_{pb}^{+}(M)\,S_{\mathrm{base}}\,S_{\mathrm{drag}}
\]

\[
\mathbf F_{\mathrm{base}} = -\hat{\mathbf u}\; q\,C_{d,\mathrm{base}}
\]

其中 \(E_{\mathrm{base}}=E(\mathbf R_{\mathrm{part}}(-\hat{\mathbf z}))\)，\(C_{pb}^{+}\) 为 HB-2/AEDC 底部压力系数查表（\(M=1.39\) 附近过渡）。

侧向横流阻力：

\[
\mathbf u_\perp=(u_x,u_y,0),\quad S_\perp=\|\mathbf u_\perp\|,\quad
\hat{\mathbf s}=\mathbf u_\perp/S_\perp
\]

\[
A=|s_x|\,A_{\mathrm{side},X},\qquad B=|s_y|\,A_{\mathrm{side},Y},\qquad
A_{\mathrm{side}} =
\begin{cases}
\sqrt{A^2+B^2}, & \text{round section}\\
A+B, & \text{rectangular / wing}
\end{cases}
\]

\[
E_{\mathrm{side}} = E(\mathbf R_{\mathrm{part}}\hat{\mathbf s})
\]

\[
\Delta_{\mathrm{sec}} = S_{\mathrm{slope}}\,E_{\mathrm{shoulder}}\,A_{\mathrm{ax}}\,u_z^2\,f_M(M)\,f_T(M)
\]

\[
S_{\mathrm{slope}}=
\begin{cases}
1.44, & \text{frustum}\\
0.40+4.39\sin\alpha_c, & \text{sharp cone}\\
0.20, & \text{other}
\end{cases}
\]

\[
f_M(M)=1-0.45\operatorname{clamp}\!\left(\frac{M-2}{8},0,1\right),\qquad
f_T(M)=1+0.17\,e^{-\left(\frac{M-0.89}{0.07}\right)^2}
\]

\[
\mathbf F_{\mathrm{cross}} = -\mathbf u_\perp\,q\,
\left[\Delta_{\mathrm{sec}} + A_{\mathrm{side}}\,E_{\mathrm{side}}\,C'_{d,\mathrm{side}}\,S_\perp\right]
\]

**升力面（非 Aircraft 分件）**：

\[
D_2=u_x^2+u_z^2,\qquad S_{\mathrm{ct}}=\sqrt{D_2},\qquad
\sin\alpha=\frac{u_x}{S_{\mathrm{ct}}},\quad \cos\alpha=\frac{u_z}{S_{\mathrm{ct}}}
\]

\[
AR=\operatorname{clamp}\!\left(\frac{b^2}{S_w},0.5,12\right),\qquad
S_{\mathrm{lift}}=\frac{2AR}{AR+2}\frac{1}{\sqrt{1+0.18M^2}}\left(1+0.15e^{-\left(\frac{M-1.02}{0.16}\right)^2}\right)
\]

\[
U=\frac{\sin\alpha}{0.285},\qquad
C_L=C_{L0}\,S_{\mathrm{lift}}\,\frac{2U}{1+U^{12}}\cos\alpha
\]

\[
Q_S=q\,S_w\,D_2,\qquad
D_i = Q_S\frac{C_L^2}{\pi\,AR\cdot0.82}
\]

\[
\mathbf F_{\mathrm{wing}} =
-\hat{\mathbf u}\,q\,M_{\mathrm{cd}}(M)\left(A_{\mathrm{ax}}C'_{d,\mathrm{ax}}u_z^2+
A_{\mathrm{side},Y}C'_{d,\mathrm{side}}u_y^2\right)
-\left(\cos\alpha,0,-\sin\alpha\right)Q_SC_L
\]
\[
\hspace{40mm}
-\left(\sin\alpha,0,\cos\alpha\right)\left[D_i+Q_S\cdot1.14\,M_{\mathrm{cd}}(M)\sin^2\alpha\right]
\]

跨声速压心后移（沿局部 \(-\hat{\mathbf z}\)）：

\[
\Delta z_{\mathrm{cp}} = 0.10\,L_{\mathrm{chord}}\,
e^{-\left(\frac{M-1.08}{0.22}\right)^2}
\,W_{\mathrm{ramp}}\!\left(\frac{M-0.55}{0.15}\right)
W_{\mathrm{ramp}}\!\left(\frac{1.60-M}{0.15}\right)
\]

**防热盾（浅球冠，热面朝局部 \(-Z\)）**：

\[
R=\tfrac12\min(D_x,D_y),\quad R_c=2.5R,\quad \mathbf p_0=(0,0,-D_z/2)
\]

\[
\mathbf V_t=\mathbf V+\boldsymbol\omega\times\mathbf p_0
\]

\[
\mathbf g=\left(\frac{V_{t,x}}{R_c}+\omega_y,\;\frac{V_{t,y}}{R_c}-\omega_x,\;0\right)
\]

\[
\boldsymbol\delta = \operatorname{clamp}\!\left(
\mathbf g\frac{R^2}{2\max(-V_z,0.01)},\,0.75R\right)
\]

\[
L_{\mathrm{shield}}=\frac12\rho\,M_{\mathrm{cd}}\,C'_{d,\mathrm{rev}}\,A_{\mathrm{ax}}\,
E(-\hat{\mathbf z})\,V_z^2
\]

\[
\mathbf F_{\mathrm{shield}}=
\left(\hat{\mathbf z}-\frac{\boldsymbol\delta}{R_c}\right)L_{\mathrm{shield}}
-\mathbf V_{\mathrm{lat}}\left[\frac12\rho\,M_{\mathrm{cd}}\,E_{\mathrm{side}}\,C'_{d,\mathrm{side}}\,(2RD_z)\,\|\mathbf V_{\mathrm{lat}}\|\right]
\]

### 4.3 单件飞机集总模型（AeroShape = Aircraft）

局部流方向 `D` 在机体系定义 \(\alpha=\operatorname{atan2}(-D_x,D_z)\)、\(\beta=\arcsin(D_y)\)；\(D_\perp^2=D_x^2+D_z^2\)。

\[
C_{L\alpha}(M) = C_{L\alpha,0}\,f_{L,M}(M)\,D_\perp^2
\]

其中 \(f_{L,M}(M)\) 为马赫表（M=0…3 分段线性）。升力系数：

\[
C_L=
\begin{cases}
\operatorname{clamp}\!\left(C_{L\alpha}\alpha,\,-C_{L,\max},C_{L,\max}\right), & |\alpha|\le\alpha_{\mathrm{stall}}\\[1mm]
\operatorname{lerp}\!\left(
\operatorname{sign}(\alpha)C_{L,\mathrm{stall}},\,
1.05\sin(2\alpha),\,\operatorname{smoothstep}(t)\right),
& |\alpha|>\alpha_{\mathrm{stall}}
\end{cases}
\]

\[
t=\operatorname{clamp}\!\left(\frac{|\alpha|-\alpha_{\mathrm{stall}}}{7^\circ},0,1\right)
\]

阻力系数：

\[
C_{D,i} = \frac{C_L^2\,K_i}{\pi\,AR\,0.85}
\]

\[
C_{D,\mathrm{sep}} = 0.45\sin^2\alpha\,
\operatorname{clamp}\!\left(\frac{|\alpha|-0.55\alpha_{\mathrm{stall}}}{0.75\alpha_{\mathrm{stall}}},0,1\right)
\]

\[
C_{D,\beta} = \frac{A_{\mathrm{side}}}{S_w}\,0.30\,|D_y|^3
\]

\[
C_{D0} = \frac{A_{D0}+A_{\mathrm{wave}}\,g_{\mathrm{wave}}(M)}{S_w}
\]

\[
g_{\mathrm{wave}}(M) =
\begin{cases}
e^{-\left(\frac{M-1.05}{0.17}\right)^2}, & M\le1.05\\
e^{-\left(\frac{M-1.05}{0.55}\right)^2}, & M>1.05
\end{cases}
+0.25\operatorname{clamp}\!\left(\frac{M-1.2}{1.3},0,1\right)
\]

\[
C_D = C_{D0}+C_{D,i}+C_{D,\mathrm{sep}}+C_{D,\beta}
\]

\[
Q_p=qD_\perp^2,\quad
\mathbf F_{\mathrm{wing}}=\left(\cos\alpha,0,\sin\alpha\right)Q_p S_w C_L
-\hat{\mathbf u}\,qS_w C_D
\]

\[
\mathbf M_{\mathrm{wing}}=\mathbf r_w\times\mathbf F_{\mathrm{wing}}
-\hat{\mathbf y}\,0.012\,Q_p S_w\overline c
\left(1+0.5\sin^2\alpha\right)
\]

水平尾翼（\(S_t,C_{L\alpha,t},l_t,\epsilon_{\mathrm{dw}}\)）：

\[
\mathbf r_t=(0,0,-l_t),\qquad
\mathbf V_t=\hat{\mathbf u}v+\boldsymbol\omega\times\mathbf r_t
\]

\[
\alpha_t=\operatorname{atan2}\!\left(-D_{t,x},\max(D_{t,z},0.05)\right),\qquad
C_{L,t}=0.95\tanh\!\left(\frac{C_{L\alpha,t}(\alpha_t-\epsilon_{\mathrm{dw}}\alpha)}{0.95}\right)
\]

\[
q_t=q\frac{\|\mathbf V_t\|^2}{\max(v^2,10^{-6})},\qquad
C_{D,t}=0.010+\frac{0.9C_{L,t}^2}{\pi\cdot4\cdot0.8}
\]

\[
\mathbf F_t=\left(\cos\alpha_t,0,\sin\alpha_t\right)q_tS_tC_{L,t}
-\hat{\mathbf u}_t\,q_tS_tC_{D,t}
\]

\[
\mathbf F\leftarrow\mathbf F+\mathbf F_t,\qquad
\mathbf M\leftarrow\mathbf M+\mathbf r_t\times\mathbf F_t
\]

机身侧力和垂尾：

\[
\beta=\arcsin(\operatorname{clamp}(D_y,-1,1)),\qquad
S_b=0.6A_{\mathrm{side}},\qquad
F_y \leftarrow F_y - q S_b |\sin\beta|\sin\beta
\]

\[
\mathbf r_v=(0,0,-l_t),\quad
\mathbf V_v=\hat{\mathbf u}v+\boldsymbol\omega\times\mathbf r_v
\]

\[
\beta_v=\arcsin(\operatorname{clamp}(D_{v,y},-1,1)),\quad
C_{L,v}=\operatorname{clamp}\!\left(-C_{L\alpha,v}\beta_v,-1,1\right)
\]

\[
\mathbf F_v=\hat{\mathbf y}\,q\frac{\|\mathbf V_v\|^2}{\max(v^2,10^{-6})}S_vC_{L,v},
\qquad
\mathbf M\leftarrow\mathbf M+\mathbf r_v\times\mathbf F_v
\]

俯仰/滚转阻尼：

\[
M_y\leftarrow M_y - qS_w\overline c^2\frac{C_{m,q}\omega_y}{2\max(v,1)}
\]

\[
M_z\leftarrow M_z - qS_w b^2\frac{C_{l,p}\omega_z}{2\max(v,1)}
\]

### 4.4 总空气动力、力矩与 12 g 限制

\[
\mathbf F_{\mathrm{aero}} = \sum_i \mathbf F_i + \mathbf F_{\mathrm{chute}}
\]

\[
\boldsymbol\tau_{\mathrm{aero}} = \sum_i (\mathbf p_i-\mathbf c)\times\mathbf F_i
\]

（Aircraft 分件使用质心臂 + 自身气动力矩；非 Aircraft 分件使用等效压心 \(\mathbf p_i\)。）

压心（按合力大小加权平均）：

\[
\mathbf p_{\mathrm{CP}} = \frac{\sum_i \|\mathbf F_i\|\,\mathbf p_i}{\sum_i \|\mathbf F_i\|}
\]

部件总载荷与 12 g 安全限制（\(M\) 为飞船湿质量）：

\[
F_{\max} = 12\cdot g_0\,M
\]

若 \(\|\mathbf F_{\mathrm{aero}}\|>F_{\max}\)，整体缩放：

\[
s = \frac{F_{\max}}{\|\mathbf F_{\mathrm{aero}}\|},\qquad
\mathbf F\leftarrow s\mathbf F,\qquad
\boldsymbol\tau\leftarrow s\boldsymbol\tau
\]

结构载荷估算：

\[
L_{\mathrm{load}} = |T_{\mathrm{thrust}}| + |F_{\mathrm{drag}}| + \|\mathbf F_{\mathrm{lift}}\|
\]

### 4.5 降落伞

标准阻力（\(C_D^{\mathrm{chute}}=1.2\)，面积含开伞充气）：

\[
F_{\mathrm{chute}} = \frac12\rho v^2 A_{\mathrm{eff}}\,C_D^{\mathrm{chute}}
\cdot f_{\mathrm{open}}(t)
\]

主伞展开面积（\(A_0\) 为额定主伞面积，\(u=\operatorname{clamp}(t_{\mathrm{phase}}/1.5\,\mathrm s,0,1)\)）：

\[
A_{\mathrm{drogue}} = 0.18\,A_0\,u
\]

\[
A_{\mathrm{main}} = 0.18A_0 + 0.82A_0\,u
\]

开伞冲击系数（峰值 1.8，半程最大）：

\[
f_{\mathrm{open}}(u)=1+0.8\cdot4u(1-u)
\]

展开条件：

\[
v_{\mathrm{down}}< -5\,\mathrm{m/s},\quad
0<z_{\mathrm{agl}}<2500\,\mathrm m,\quad
q<40000\,\mathrm{Pa}
\]

分级门槛：下降伞在 \(z_{\mathrm{agl}}\le3000\) m、下降速度 \(<-5\) m/s；主伞需下降伞已持续 \(\ge0.8\) s、\(v_{\mathrm{down}}<-3\) m/s、\(z_{\mathrm{agl}}\le900\) m。开伞后若超过 \(40000\) Pa 或温度过高会撕毁/失效。

---

## 5. 推进、RCS 与执行机构

### 5.1 火箭发动机

当前级总额定推力与比冲：

\[
T_{\max} = \sum_{j\in \mathrm{stage}} T_{\max,j},\qquad
I_{sp} = \frac{\sum_j T_{\max,j}I_{sp,j}}{\sum_j T_{\max,j}}
\]

指令推力与消耗质量：

\[
T_{\mathrm{req}} = T_{\max}\,\tau_{\mathrm{throttle}}\,k_{\mathrm{thrust}}
\]

\[
\dot m_{\mathrm{req}} = \frac{T_{\mathrm{req}}}{I_{sp}\,g_0},\qquad
\Delta m_{\mathrm{req}} = \dot m_{\mathrm{req}}\,\Delta t
\]

燃料不足时按可用质量比例缩放实际推力：

\[
\Delta m = \min(\Delta m_{\mathrm{req}}, m_{\mathrm{fuel}}),\qquad
T_{\mathrm{actual}} = T_{\mathrm{req}}\frac{\Delta m}{\max(\Delta m_{\mathrm{req}},10^{-12})}
\]

\(k_{\mathrm{thrust}}=1\) 为火箭/恒定推力发动机；吸空气发动机见下。各发动机按额定推力比例分摊，喷口方向由摆角决定：

\[
\mathbf F_{\mathrm{engine,local}} = \sum_j S_j\,\mathbf d_j(\delta),\qquad
S_j = T_{\mathrm{actual}}\frac{T_{\max,j}}{T_{\max}}
\]

\[
\boldsymbol\tau_{\mathrm{engine}} = \sum_j (\mathbf p_{\mathrm{mount},j}-\mathbf c_{\mathrm{wet}})\times S_j\mathbf d_j
\]

### 5.2 吸空气发动机

\[
k_{\mathrm{thrust}}(M,\rho/\rho_0) = f_M(M)\cdot\operatorname{clamp}\!\left(\frac{\rho}{\rho_0},0,1.15\right)
\]

\(f_M(M)\) 在 \(M=\{0,0.4,0.8,0.95,1.05,1.2,1.4,1.6,1.8,2.0,2.2,2.6,3.0\}\) 上对
\(\{1.0,0.96,0.93,0.97,1.04,1.18,1.36,1.42,1.26,0.90,0.65,0.35,0.20\}\) 分段线性插值；\(M\) 先 clamp 到 \([0,3]\)。参考密度取海平面采样值。

### 5.3 质量、推重比与 Δv

湿质量、干质量、燃料：

\[
m_{\mathrm{dry}} = \sum_{i\in \mathrm{active}} (m_{\mathrm{dry},i}-m_{\mathrm{ablated},i}) + m_{\mathrm{payload}}
\]

\[
m_{\mathrm{wet}} = m_{\mathrm{dry}} + \sum_i m_{\mathrm{fuel},i}
\]

单级理想 Δv 与总 Δv：

\[
\Delta v_s = I_{sp,s}\,g_0\ln\!\left(\frac{m_{\mathrm{before},s}}{m_{\mathrm{after},s}}\right)
\]

\[
\Delta v_{\mathrm{total}} = \sum_s \Delta v_s
\]

其中 \(m_{\mathrm{after},s}=m_{\mathrm{before},s}-m_{\mathrm{fuel},s}\)（后续级继续扣除干重）。TWR：

\[
\mathrm{TWR} = \frac{T_{\max}}{m_{\mathrm{wet}}\,g_0}
\]

当地重力：

\[
g(r) = \frac{\mu_{\mathrm{body}}}{r^2}
\]

发射台吸附解锁条件：

\[
T_{\mathrm{req}} > m_{\mathrm{wet}}\,g_{\mathrm{local}}\cdot1.02
\]

### 5.4 RCS 喷口分配

每个喷口有位置 \(\mathbf p_j\)、力 \(\mathbf F_j\)（N）、比冲 \(I_{sp,j}\)、所属级。对请求平移方向 \(\hat{\mathbf d}\)、幅值 \(u\in[0,1]\)：

\[
f_j^{(0)} = \max\!\left(0,\frac{\hat{\mathbf d}\cdot\mathbf F_j}{\|\mathbf F_j\|}\right)\min(\|\mathbf u\|,1)
\]

\[
\mathbf F_{\mathrm{RCS}}=\sum_j f_j\mathbf F_j,\qquad
\boldsymbol\tau_{\mathrm{RCS}}=\sum_j f_j(\mathbf p_j-\mathbf c_{\mathrm{wet}})\times\mathbf F_j
\]

燃油流量：

\[
\dot m_j = f_j\frac{\|\mathbf F_j\|}{I_{sp,j}g_0}
\]

当开启平衡（`bBalance`）时，用带力矩权重的有界最小二乘迭代调整 \(f_j\in[0,1]\)，目标为 \(\hat{\mathbf d}F_{\mathrm{des}}\) 且力矩最小：

\[
w_\tau = \frac{64}{L_{\max}^2},\qquad
\nabla_j = \left(\mathbf F_{\mathrm{des}}-\mathbf F_{\mathrm{RCS}}\right)\cdot\mathbf F_j
-w_\tau\,\boldsymbol\tau_{\mathrm{RCS}}\cdot\mathbf T_j
\]

\[
\Delta f_j = \frac{\nabla_j}{\|\mathbf F_j\|^2+w_\tau\|\mathbf T_j\|^2},\qquad
f_j\leftarrow\operatorname{clamp}(f_j+\Delta f_j,0,1)
\]

其中 \(\mathbf T_j=(\mathbf p_j-\mathbf c_{\mathrm{wet}})\times\mathbf F_j\)，最多 32 轮，收敛阈值 \(10^{-5}\)。

### 5.5 姿态执行机构权限

摆角权限（推力矢量倾斜 \(\delta_{\max}\)，推力臂 \((\Delta x,\Delta y,\Delta z)\) 为推力中心相对湿质心）：

\[
T_{\mathrm{gimbal}} = T\sin\delta_{\max}
\begin{pmatrix}
|\Delta y|+|\Delta z|\\
|\Delta x|+|\Delta z|\\
|\Delta x|+|\Delta y|
\end{pmatrix}
\]

RCS 权限（各可用喷口绝对力矩和）：

\[
\boldsymbol\tau_{\mathrm{RCS,max}} = \sum_j |(\mathbf p_j-\mathbf c)\times\mathbf F_j|
\]

反作用轮：

\[
\mathbf s = \operatorname{clamp}\!\left(\frac{|\mathbf L_{\mathrm{wheel}}|}{L_{\mathrm{cap}}},0,1\right)
\]

\[
\boldsymbol\tau_{\mathrm{wheel}} = \boldsymbol\tau_{\mathrm{rated}}\odot(1-\mathbf s)
\]

\[
\mathbf L_{\mathrm{wheel}} \leftarrow \operatorname{clamp}\!\left(\mathbf L_{\mathrm{wheel}}+\boldsymbol\tau_{\mathrm{wheel}}\Delta t,\,-L_{\mathrm{cap}},L_{\mathrm{cap}}\right)
\]

无输入轴以时间常数 0.1 s 缓慢卸载：

\[
L_{\mathrm{wheel},i}\leftarrow L_{\mathrm{wheel},i}\,e^{-0.1\Delta t}
\quad(\text{when }|\tau_{\mathrm{wheel},i}|\le10^{-6})
\]

总权限按轴合成：\(\boldsymbol\tau_{\max}=\boldsymbol\tau_{\mathrm{gimbal}}+\boldsymbol\tau_{\mathrm{RCS}}+\boldsymbol\tau_{\mathrm{wheel}}\)；请求力矩逐轴 clamp 到 \(\pm\tau_{\max,i}\)。

---

## 6. 质量、惯量与刚体动力学

### 6.1 部件质量与惯量

部件干质量 \(m_{\mathrm{dry}}\)、燃料质量 \(m_{\mathrm{fuel}}=Capacity\cdot Fill\)，烧蚀损失 \(m_{\mathrm{ablated}}\)：

\[
m_i = \max(m_{\mathrm{dry},i}-m_{\mathrm{ablated},i},0)+m_{\mathrm{fuel},i}
\]

无显式惯量时按实心长方体：

\[
I_x = \frac{m}{12}(D_y^2+D_z^2),\quad
I_y = \frac{m}{12}(D_x^2+D_z^2),\quad
I_z = \frac{m}{12}(D_x^2+D_y^2)
\]

燃料使用“每千克惯量”张量 \(\mathbf I^{(1)}=\mathbf I_{\mathrm{dry}}/m_{\mathrm{dry}}\)（未配置时同上式除以 \(m\)）：

\[
\mathbf I_{\mathrm{fuel}} = \mathbf I^{(1)} m_{\mathrm{cap}}
\]

圆台（frustum，下半径 \(B=D/2\)、上半径 \(T=D_{\mathrm{top}}/2\)、高 \(H\)）：

\[
S = B^2+BT+T^2
\]

\[
\bar z = H\frac{B^2+2BT+3T^2}{4S},\qquad
q = \frac{B^2+3BT+6T^2}{10S}
\]

\[
z_{\mathrm{cm}} = \bar z - \frac{H}{2}
\]

\[
I_{\mathrm{polar}} = 0.3\,m\frac{B^4+B^3T+B^2T^2+BT^3+T^4}{S}
\]

\[
I_{\mathrm{trans}} = 0.5I_{\mathrm{polar}}+mH^2(q-\bar z^2/H^2)
\]

部件局部惯量旋转到飞船轴系：

\[
\mathbf I_{\mathrm{vessel}} = \mathbf R_{\mathrm{part}}\,\mathbf I_{\mathrm{local}}\,\mathbf R_{\mathrm{part}}^T
\]

### 6.2 质量分布合并与平行轴定理

合并新增质量 \(m_2\)、质心 \(\mathbf c_2\)、惯量 \(\mathbf I_2\) 到当前分布 \((m_1,\mathbf c_1,\mathbf I_1)\)：

\[
M = m_1+m_2,\qquad
\mathbf d = \mathbf c_2-\mathbf c_1
\]

\[
\mu = \frac{m_1m_2}{M}
\]

\[
\mathbf I = \mathbf I_1+\mathbf I_2+\mu\left(\|\mathbf d\|^2\mathbf 1-\mathbf d\mathbf d^T\right)
\]

\[
\mathbf c = \mathbf c_1+\mathbf d\frac{m_2}{M},\qquad M\leftarrow M
\]

燃料按级共享填充率 \(Fill_s=m_{fuel,s}/Capacity_s\)，湿分布 = 干分布逐级合并 \((Fill_s m_{fuel,s}, \mathbf c_{fuel,s}, Fill_s\mathbf I_{fuel,s})\)，再合并对接质量。

### 6.3 参考原点、质心与点速度

飞船参考原点位置/速度 \(\mathbf r_o,\mathbf v_o\)，质心局部偏移 \(\mathbf c\)，姿态 \(\mathbf R\)：

\[
\mathbf r_{\mathrm{com}} = \mathbf r_o + \mathbf R\mathbf c
\]

\[
\mathbf v_{\mathrm{com}} = \mathbf v_o + \mathbf R(\boldsymbol\omega\times\mathbf c)
\]

任意局部点 \(\mathbf p\) 的惯性速度：

\[
\mathbf v(\mathbf p) = \mathbf v_o + \mathbf R(\boldsymbol\omega\times\mathbf p)
\]

在局部点施加局部冲量 \(\mathbf J\)（N·s）：

\[
\Delta\boldsymbol\omega = \mathbf I^{-1}\left[(\mathbf p-\mathbf c)\times\mathbf J\right]
\]

\[
\Delta\mathbf v_{\mathrm{com}} = \frac{\mathbf J}{m}
\]

\[
\Delta\mathbf v_o = \Delta\mathbf v_{\mathrm{com}} - \Delta\boldsymbol\omega\times\mathbf c
\]

### 6.4 平动与转动积分

手动固定子步（120 Hz 基准，接触时最多 16 个子步，每子步 \(\le 1/120\) s）：

\[
\mathbf v \leftarrow \mathbf v + \mathbf a\,\Delta t,\qquad
\mathbf x \leftarrow \mathbf x + \mathbf v\,\Delta t
\]

这是半隐式（symplectic）Euler。

转动使用完整 3×3 惯量张量与欧拉方程：

\[
\mathbf I\dot{\boldsymbol\omega}+\boldsymbol\omega\times(\mathbf I\boldsymbol\omega)=\boldsymbol\tau
\quad\Longrightarrow\quad
\dot{\boldsymbol\omega}=\mathbf I^{-1}\left[\boldsymbol\tau-\boldsymbol\omega\times(\mathbf I\boldsymbol\omega)\right]
\]

四元数姿态导数：

\[
\dot{\mathbf q} = \frac12\,\mathbf q\otimes(0,\boldsymbol\omega)
\]

实现用 RK4 同时推进 \(\boldsymbol\omega\) 与姿态增量 \(\Delta\mathbf q\)，每步归一化。之后施加气动阻尼与角速度上限：

\[
\boldsymbol\omega \leftarrow \boldsymbol\omega\,e^{-1.4\Delta t},\qquad
\|\boldsymbol\omega\|\le1.8\,\mathrm{rad/s}
\]

纯力偶导致 \(\boldsymbol\omega\) 变化时，为保持参考原点速度定义，修正：

\[
\mathbf v_o \leftarrow \mathbf v_o + \mathbf R_{\mathrm{before}}(\boldsymbol\omega_{\mathrm{before}}\times\mathbf c)
- \mathbf R_{\mathrm{after}}(\boldsymbol\omega_{\mathrm{after}}\times\mathbf c)
\]

惯量逆矩阵通过对称特征分解求逆，特征值下限 \(10^{-3}\,\mathrm{kg\,m^2}\)（避免细长/空组件奇异）。

### 6.5 多体守恒量与分离冲量

关于参考点的角动量：

\[
\mathbf L = \mathbf R(\mathbf I\boldsymbol\omega)
+ m\,\mathbf r_{\mathrm{com}}\times\mathbf v_{\mathrm{com}}
\]

动能：

\[
T = \frac12 m\|\mathbf v_{\mathrm{com}}\|^2
+\frac12\boldsymbol\omega\cdot(\mathbf I\boldsymbol\omega)
\]

关节释放时在各自锚点施加等大反向冲量（局部 A 为 \(\mathbf J_A\)）：

\[
\mathbf J_B = -\mathbf R_B^{-1}\mathbf R_A\mathbf J_A
\]

多体分裂/交接核对质量、线动量、角动量误差；守恒判据为归一化误差 \(\le10^{-8}\)。

### 6.6 碎片/飞船胶囊碰撞

两胶囊轴线最近点 \(\mathbf C_A,\mathbf C_B\)，半径 \(R_A,R_B\)：

\[
\mathbf d=\mathbf C_A-\mathbf C_B,\quad
\delta=\|\mathbf d\|
\]

\[
p = R_A+R_B-\delta,\qquad
\mathbf n = \frac{\mathbf C_A-\mathbf C_B}{\delta}
\quad(\delta>10^{-9})
\]

表面接触点取两表面中点：

\[
\mathbf P_A=\mathbf C_A-\mathbf n R_A,\quad
\mathbf P_B=\mathbf C_B+\mathbf n R_B,\quad
\mathbf P=\frac{\mathbf P_A+\mathbf P_B}{2}
\]

接触点相对速度 \(\mathbf v_{\mathrm{rel}}=\mathbf v_A(\mathbf P)-\mathbf v_B(\mathbf P)\)，法向速度 \(v_n=\mathbf v_{\mathrm{rel}}\cdot\mathbf n\)。若 \(v_n<-10^{-4}\)：

\[
K_n = \frac{1}{m_A}+\frac{1}{m_B}
+\left(\mathbf r_A\times\mathbf n\right)^T\mathbf I_A^{-1}\left(\mathbf r_A\times\mathbf n\right)
+\left(\mathbf r_B\times\mathbf n\right)^T\mathbf I_B^{-1}\left(\mathbf r_B\times\mathbf n\right)
\]

恢复系数：

\[
e = 
\begin{cases}
0.12, & |v_n|>0.5\\
0, & \text{otherwise}
\end{cases}
\]

\[
J_n = \max\!\left(0,\,-\frac{(1+e)v_n}{K_n}\right)
\]

切向（\(\mathbf v_t=\mathbf v_{\mathrm{rel}}-v_n\mathbf n\)，\(\hat{\mathbf t}=\mathbf v_t/\|\mathbf v_t\|\)）：

\[
K_t = \frac{1}{m_A}+\frac{1}{m_B}
+\left(\mathbf r_A\times\hat{\mathbf t}\right)^T\mathbf I_A^{-1}\left(\mathbf r_A\times\hat{\mathbf t}\right)
+\left(\mathbf r_B\times\hat{\mathbf t}\right)^T\mathbf I_B^{-1}\left(\mathbf r_B\times\hat{\mathbf t}\right)
\]

\[
J_t = \operatorname{clamp}\!\left(-\frac{\mathbf v_{\mathrm{rel}}\cdot\hat{\mathbf t}}{K_t},\,-0.55J_n,\,0.55J_n\right)
\]

冲量 \(\mathbf J=J_n\mathbf n+J_t\hat{\mathbf t}\) 等大反向施加于 A/B。当 \(v_n\le0.05\) 时做温和位置分离（slop=0.006 m，系数 0.55，按逆质量分配）。

---

## 7. 姿态控制

### 7.1 误差四元数、速率指令

当前姿态 \(\mathbf q_c\)、期望姿态 \(\mathbf q_d\)（均 body→world）：

\[
\mathbf q_e = \operatorname{shortest}\!\left(\mathbf q_c^{-1}\mathbf q_d\right)
\]

若 \(w<0\) 取 \(-\mathbf q_e\) 以保证最短弧。轴角：

\[
\theta = 2\arccos(w),\qquad
\hat{\mathbf a} = \frac{(x,y,z)}{\sqrt{1-w^2}}
\]

速率指令（最大角速率 \(\omega_{\max}\)，角度增益 \(k_\theta\)）：

\[
\boldsymbol\omega_{\mathrm{cmd}} = \hat{\mathbf a}\,
\min\!\left(\omega_{\max},\, k_\theta\theta\right)
\]

### 7.2 力矩指令

对角/一般惯量形式（限幅前）：

\[
\mathbf I_{\mathrm{cmd}} = \mathbf I\left[k_\omega(\boldsymbol\omega_{\mathrm{cmd}}-\boldsymbol\omega)\right]
\]

完整张量 + 陀螺补偿：

\[
\boldsymbol\tau_{\mathrm{cmd}} =
\mathbf I\left[k_\omega(\boldsymbol\omega_{\mathrm{cmd}}-\boldsymbol\omega)\right]
+\boldsymbol\omega\times(\mathbf I\boldsymbol\omega)
\]

逐轴限幅：

\[
\tau_i = \operatorname{clamp}\!\left(\tau_{\mathrm{cmd},i},\,-\tau_{\max,i},\,\tau_{\max,i}\right)
\]

积分角速率（旧/简化路径）：

\[
\dot{\boldsymbol\omega} = \mathbf I^{-1}\left[\boldsymbol\tau-\boldsymbol\omega\times(\mathbf I\boldsymbol\omega)\right]
\]

姿态积分：

\[
\mathbf q \leftarrow \left[\mathbf q\otimes\left(\hat{\boldsymbol\omega},\,\|\boldsymbol\omega\|\Delta t\right)\right]_{\mathrm{norm}}
\]

SAS 关闭后的释放阻尼仅在飞行员曾操作姿态的短窗口内激活，目标速率 0；着陆且油门<0.05有额外强阻尼（时间常数见 `ATTITUDE_CONTROL.md`）。

---

## 8. 接触、约束与地形物理层

### 8.1 接触分离与几何

接触法线 \(\mathbf n\) 由 B 指向 A；对静态地形/甲板（\(B=\text{INDEX\_NONE}\)）：

\[
\phi = \mathbf n\cdot\mathbf p_A - d_{\mathrm{plane}}
\]

对两刚体：

\[
\phi = \mathbf n\cdot(\mathbf p_A-\mathbf p_B)
\]

其中 \(\mathbf p_A=\mathbf x_A+\mathbf R_A\mathbf r_A\)，\(\mathbf p_B=\mathbf x_B+\mathbf R_B\mathbf r_B\)；\(\phi<0\) 为穿透。软接触在 \(\phi<0\) 激活，硬接触在 \(\phi\le h_{\mathrm{margin}}\)（默认 0.002 m）激活。

材料组合：

\[
\mu_s=\sqrt{\mu_{s,A}\mu_{s,B}},\qquad
\mu_d=\sqrt{\mu_{d,A}\mu_{d,B}},\qquad
e=\min(e_A,e_B)
\]

仅当两侧都是软接触时：

\[
k=\min(k_A,k_B),\qquad d=\min(d_A,d_B)
\]

### 8.2 有效质量与顺序冲量

任一点沿世界方向 \(\hat{\mathbf d}\) 的有效逆质量：

\[
K(\hat{\mathbf d}) = \frac{1}{m_A}+\frac{1}{m_B}
+\left(\mathbf r_A\times\hat{\mathbf d}\right)^T\mathbf I_A^{-1}
\left(\mathbf r_A\times\hat{\mathbf d}\right)
+\left(\mathbf r_B\times\hat{\mathbf d}\right)^T\mathbf I_B^{-1}
\left(\mathbf r_B\times\hat{\mathbf d}\right)
\]

接触点相对速度 \(\mathbf v_{\mathrm{rel}}=\mathbf v_A(\mathbf p_A)-\mathbf v_B(\mathbf p_B)\)，法向速度 \(v_n=\mathbf v_{\mathrm{rel}}\cdot\mathbf n\)。

硬接触恢复偏置：

\[
b =
\begin{cases}
e\,v_{n,0}, & v_{n,0} < -v_{\mathrm{thresh}}\;(=0.5\,\mathrm{m/s})\\
0, & \text{otherwise}
\end{cases}
\]

单次迭代的硬接触法向冲量增量：

\[
\Delta\lambda = -\frac{v_n + b}{K_n},\qquad
\lambda_n^{\mathrm{new}}=\max(0,\lambda_n+\Delta\lambda)
\]

软接触（弹簧刚度 \(k\) N/m、阻尼 \(d\) N·s/m）的隐式形式：

\[
\gamma = \frac{1}{hd},\qquad
b_{\mathrm{soft}} = \frac{k}{d}\,\phi
\]

\[
\Delta\lambda = -\frac{v_n + b_{\mathrm{soft}} + \gamma\lambda_n}{K_n+\gamma}
\]

子步长 \(h=\Delta t / N_{\mathrm{sub}}\)，默认 \(N_{\mathrm{sub}}=2\)，速度迭代 6 次，位置迭代 2 次，启用 warm start。

### 8.3 库仑摩擦

切向基 \(\hat{\mathbf t}_1,\hat{\mathbf t}_2\)；滑动判定阈值 \(v_s=0.05\) m/s。切向累计冲量 \(\boldsymbol\lambda_t=\lambda_{t1}\hat{\mathbf t}_1+\lambda_{t2}\hat{\mathbf t}_2\) 逐轴更新：

\[
\Delta\lambda_{t1} = -\frac{\mathbf v_{\mathrm{rel}}\cdot\hat{\mathbf t}_1}{K_{t1}},\qquad
\Delta\lambda_{t2} = -\frac{\mathbf v_{\mathrm{rel}}\cdot\hat{\mathbf t}_2}{K_{t2}}
\]

\[
\mu = 
\begin{cases}
\mu_s, & \|\mathbf v_t\|\le v_s\;\text{and not sliding}\\
\mu_d, & \text{sliding}
\end{cases}
\]

\[
\|\boldsymbol\lambda_t\|\le \mu\lambda_n
\]

若超限则等比例缩放 \(\boldsymbol\lambda_t\leftarrow \mu\lambda_n\boldsymbol\lambda_t/\|\boldsymbol\lambda_t\|\)。

位置修正（仅硬接触；不改速度）：

\[
p = -\phi - s_{\mathrm{pen}}\quad(s_{\mathrm{pen}}=0.005\,\mathrm m)
\]

\[
c = \min\!\left(p\,\beta,\;c_{\max}\right)\quad(\beta=0.2,\;c_{\max}=0.2\,\mathrm m)
\]

用“伪时间 1 s”的广义位置冲量沿 \(\mathbf n\) 修正位置与姿态：

\[
\Delta\mathbf x_A = \frac{\mathbf n c/K}{m_A},\qquad
\Delta\boldsymbol\theta_A = \mathbf I_A^{-1}\left[\mathbf r_A\times\left(\mathbf n c/K\right)\right]
\]

（实际实现通过 `ApplyPositionImpulse` 等价完成。）

### 8.4 地形接触层（解析路径/多支撑点）

默认接触模型：法向加速度刚度 \(k_{\mathrm{acc}}=60\,\mathrm{s^{-2}}\)，阻尼 \(c_{\mathrm{acc}}=15.5\,\mathrm{s^{-1}}\)，乘以湿质量得到 \(k=m k_{\mathrm{acc}}\)、\(d=m c_{\mathrm{acc}}\)。

- 无腿多支撑船腹：最多 4 个代理盒支撑点，支撑材料份额 \(1/(N+1)\)，摩擦/法向锚点在船体原点平面；球/圆柱/锥体按代理盒角点或圆台边缘点生成。
- 着陆腿：\(N\) 个腿尖各一份法向支撑（份额 \(1/(N+1)\)），腿材料因子 \(k\) 乘 0.45、\(d\) 乘 1.35；摩擦锚点位于船体原点与腿下探平面，所有腿共享总刚度。
- 发射台/单点路径：单点 root 平面，系数 60 / 15.5，接触材质默认 \(\mu=0.8, e=0\)。
- 飞机起落架：每个轮子一份软接触，\(k_{\mathrm{acc}}=180\)、\(c_{\mathrm{acc}}=24\)，份额 \(1/N_{\mathrm{wheel}}\)；摩擦系数按油门状态取滚动 0.04 或刹车 0.35。

支撑点/腿部深度与压缩：

\[
d_i = (\mathbf P_{\mathrm{floor},i}-\mathbf P_{\mathrm{tip},i})\cdot\mathbf n_i
\]

地面采样速度：

\[
\mathbf v_{\mathrm{ground}} = \boldsymbol\omega_{\mathrm{planet}}\times(\mathbf r-\mathbf r_{\mathrm{body}})
\]

（由 `SampleFloor` 返回 PQS/甲板高度、法线与速度。）

腿尖弹簧解析辅助公式（无接触求解器时）：

\[
a = \max\!\left(0,\;
k_s\left[\min(\delta,\delta_{\max})+10\max(0,\delta-\delta_{\max})\right]
+ c_s v_{\mathrm{closing}}\right)
\]

\[
F_n = m\,\text{share}\,a
\]

摩擦反力：

\[
\mathbf F_f = \operatorname{clamp}\!\left(-m\,\text{share}\,\min(6,1/\Delta t)\,
\mathbf v_{\mathrm{slip}},\;0.8F_n\right)
\]

其中 \(\delta_{\max}=LegStroke=0.6\) m；静态/动态库仑上限为 \(0.8F_n\)。

### 8.5 近地 Chaos 刚体层

PQS 碰撞 twin 是运动学三角网格，接触材质为**零摩擦、零恢复**；Chaos 求解器只提供法向支撑与多形状接触。局部切向摩擦由 `TickChaosSurface` 以解析方式补偿，作用在湿质心：

\[
\mathbf V_{\mathrm{com,rel}} = \mathbf V_{\mathrm{world,COM}} + \mathbf v_{\mathrm{frame}}
- \boldsymbol\omega_{\mathrm{planet}}\times\mathbf r_{\mathrm{com}}
\]

\[
\mathbf V_t = \mathbf V_{\mathrm{com,rel}}
-\hat{\mathbf r}_{\mathrm{com}}(\mathbf V_{\mathrm{com,rel}}\cdot\hat{\mathbf r}_{\mathrm{com}})
\]

\[
a_{\max}=0.55\,\max(g_{\mathrm{local}},0.1),\quad
s_f = \min\!\left(20,\frac{a_{\max}}{\|\mathbf V_t\|}\right)
\]

\[
\mathbf a_{\mathrm{friction}} = -s_f\,\mathbf V_t
\]

角速度阻尼：

\[
\mathbf a_{\omega} = \operatorname{clamp}\!\left(-6\boldsymbol\omega,\;2.5\,\mathrm{rad/s^2}\right)
\]

进入/离开/命中速度换算与 1.5 节的 \(\mathbf v_{\mathrm{frame}}\)、\(\mathbf a_{\mathrm{fict}}\) 一致；接触支撑探针返回每部件法向力，平分 \(m\,g\) 以记账，但刚体受力主要由 Chaos 接触与上述补偿提供。

### 8.6 约束行（关节/闭环）

对一般标量约束行 \(J\mathbf v\)、目标速度 \(v^\*\)：

\[
K = J\mathbf M^{-1}J^T
\]

硬双边行：

\[
\Delta\lambda = -\frac{J\mathbf v - v^\*}{K}
\]

软行：

\[
\gamma=\frac{1}{hd},\qquad b=\frac{k}{d}e_{\mathrm{pos}}
\]

\[
\Delta\lambda = -\frac{J\mathbf v+b+\gamma\lambda}{K+\gamma}
\]

单边行 \(\lambda\ge0\)；硬双边固定关节（3 平动+3 转动）按 6×6 有效质量块整体高斯消元求解。锚点位置误差：

\[
e_{\mathrm{pos}} = (\mathbf x_A+\mathbf R_A\mathbf a_A-\mathbf x_B-\mathbf R_B\mathbf a_B)\cdot\hat{\mathbf d}-\text{offset}
\]

相对转动误差投影到轴：

\[
e_{\mathrm{rot}} = \left[\operatorname{rotvec}\!\left(\mathbf R_A\mathbf R_{\mathrm{rest}}\mathbf R_B^{-1}\right)\right]\cdot\hat{\mathbf d}
\]

---

## 9. 起落架、降落伞、结构与损伤

### 9.1 起落架 / 硬着陆

起落架接触压缩：

\[
\delta_i = -\mathbf n_i\cdot(\mathbf r_{\mathrm{tip},i}+\text{RootHeight})
\]

单腿法向加速度与力（解析辅助路径）：

\[
a = \max\!\left(0,\;
k_s\left[\min(\delta,\delta_{\max})+10(\delta-\delta_{\max})_+\right]
+ c_s v_{\mathrm{closing}}\right)
\]

\[
F_n = m\,\frac{1}{N_{\mathrm{legs}}}\,a
\]

着陆腿参数：\(k_{\mathrm{acc}}=60\cdot0.45\)、\(c_{\mathrm{acc}}=15.5\cdot1.35\)；接触质量按腿数均分。

硬着陆伤害判据（相对旋转地表速度）：

\[
v_{\mathrm{impact}} = \|\mathbf v_{\mathrm{contact}} - \mathbf v_{\mathrm{surface}}\|
\]

\[
v_{\mathrm{impact}} > v_{\mathrm{crash,tol}}
\quad\Longrightarrow\quad
\text{structural damage / fracture}
\]

等效减速度（超过容限的动能，压溃距离 \(d_c=0.25\) m）：

\[
a_{\mathrm{eq}} = \frac{v_{\mathrm{impact}}^2 - v_{\mathrm{crash,tol}}^2}{2d_c}
\]

飞机起落架只把相对地表速度的**法向分量**作为撞击量；水平滑跑速度不算撞击。

### 9.2 烧蚀辅助公式（显式/独立接口）

`CosmRecovery` 的显式烧蚀脉冲（与逐节点飞行热模型独立，供旧接口/测试使用）：

\[
\dot f_{\mathrm{abl}} =
\begin{cases}
(q - 2.0\times10^6)\cdot\dfrac{10^{-4}}{10^6}, & q>2.0\times10^6\,\mathrm{W/m^2}\\
0, & \text{otherwise}
\end{cases}
\]

\[
f_{\mathrm{abl}} = \operatorname{clamp}\!\left(\dot f_{\mathrm{abl}}\,\Delta t,0,1\right)
\]

### 9.3 结构载荷、强度与利用率

部件连接额定强度：

\[
S_{\mathrm{joint}} = 1.5\times10^6 + 2.5\times10^5\,m_{\mathrm{dry}}\;\mathrm N
\]

发动机连接乘 1.2；VAB 支撑（strut）在容量上乘 2.6（或按配置）。关节容量：

\[
C_{\mathrm{axial}}=C_{\mathrm{shear}}=S,\qquad
C_{\mathrm{bending}}=C_{\mathrm{torsion}}=S\cdot L_{\mathrm{arm}}
\]

配置了分项强度时分别覆盖 \(C_{\mathrm{shear}},C_{\mathrm{bending}},C_{\mathrm{torsion}}\)。

树形结构自底向上聚合（对子树 \(s\)）：

\[
\mathbf F_s = \sum_{i\in s}\left(m_i\mathbf a_i-\mathbf F_{\mathrm{ext},i}\right)
\]

\[
\mathbf M_s = \sum_{i\in s}\left[-\boldsymbol\tau_{\mathrm{ext},i}
+(\mathbf c_i-\mathbf c_s)\times(m_i\mathbf a_i-\mathbf F_{\mathrm{ext},i})\right]
\]

关节处（关节位置 \(\mathbf p_j\)、轴 \(\hat{\mathbf a}\)）：

\[
\mathbf M_j = \mathbf M_s + (\mathbf c_s-\mathbf p_j)\times\mathbf F_s
\]

\[
F_{\mathrm{axial}}=\mathbf F_s\cdot\hat{\mathbf a},\quad
F_{\mathrm{shear}}=\|\mathbf F_s-\hat{\mathbf a}F_{\mathrm{axial}}\|
\]

\[
M_{\mathrm{torsion}}=\mathbf M_j\cdot\hat{\mathbf a},\quad
M_{\mathrm{bending}}=\|\mathbf M_j-\hat{\mathbf a}M_{\mathrm{torsion}}\|
\]

分模式利用率与总利用率：

\[
u_{\mathrm{axial}}=\frac{|F_{\mathrm{axial}}|}{C_{\mathrm{axial}}},\quad
u_{\mathrm{shear}}=\frac{F_{\mathrm{shear}}}{C_{\mathrm{shear}}},\quad
u_{\mathrm{bend}}=\frac{M_{\mathrm{bending}}}{C_{\mathrm{bending}}},\quad
u_{\mathrm{tors}}=\frac{|M_{\mathrm{torsion}}|}{C_{\mathrm{torsion}}}
\]

\[
u_{\max}=\max(u_{\mathrm{axial}},u_{\mathrm{shear}},u_{\mathrm{bend}},u_{\mathrm{tors}})
\]

支撑/闭环结构：每条边按 6-DOF 弹簧组装全局刚度矩阵求解节点位移，再回读各边内力；平动刚度 \(k_t=S/L\)，转动刚度 \(k_r=S\)（单位 N·m/rad，1 m 力臂）。

### 9.4 损伤时间窗与断裂

持续过载包络：

\[
E_i(t+\Delta t)=\max\!\left(u_i(t),\,E_i(t)\,e^{-\Delta t/0.15}\right)
\]

持续损伤：

\[
D_i \leftarrow \operatorname{clamp}\!\left(
D_i + \frac{(E_i-1)_+\,\Delta t}{0.20},\,0,1\right)
\]

脉冲/硬接触损伤（\(\Delta t\) 步标记为 impulse）：

\[
D_i \leftarrow \operatorname{clamp}\!\left(
D_i + 0.5\,(u_i-1)_+,\,0,1\right)
\]

瞬断：

\[
u_i \ge 2.0 \;\Rightarrow\; D_i=1
\]

\(D_i\ge1-10^{-12}\) 时关节断裂，按结构图切分；带冗余 brace 的闭环需按动态/静态重路由处理。

### 9.5 质量/动量/能量守恒与多体拆分

分裂前后比较：

\[
\varepsilon_m = \frac{|M_{\mathrm{after}}-M_{\mathrm{before}}|}{\max(M_{\mathrm{before}},1)}
\]

\[
\varepsilon_p = \frac{\|\mathbf P_{\mathrm{after}}-\mathbf P_{\mathrm{before}}\|}
{\max(\|\mathbf P_{\mathrm{before}}\|,1)}
\]

\[
\varepsilon_L = \frac{\|\mathbf L_{\mathrm{after}}-\mathbf L_{\mathrm{before}}\|}
{\max(\|\mathbf L_{\mathrm{before}}\|,1)}
\]

判据均为 \(\le10^{-8}\) 时标记守恒。

---

## 10. 主要源码索引

| 主题 | 源码 |
|---|---|
| 宇宙时 / warp | `Plugins/CosmCore/Source/CosmCore/Private/CosmTimeSubsystem.cpp` |
| 浮动原点 / frame drag | `Plugins/CosmCore/Source/CosmCore/Private/CosmOriginSubsystem.cpp` |
| 行星自转 / 体固连 | `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmBodyRotation.cpp`, `CosmBodyFrame.cpp` |
| PQS 高度 / 噪声 | `Plugins/CosmPlanetary/Source/CosmPlanetary/Private/CosmNoise.cpp`, `CosmTerrainQuad.cpp`, `CosmTerrainLODComponent.cpp` |
| 轨道 / SOI / 引力 | `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmKepler.cpp`, `CosmOrbitSubsystem.cpp` |
| Lambert / 遭遇窗口 | `Plugins/CosmOrbital/Source/CosmOrbital/Private/CosmLambert.cpp`, `CosmEncounterWindow.cpp` |
| 大气 | `Plugins/CosmCore/Source/CosmCore/Private/CosmAtmosphere.cpp` |
| 热环境 / 逐件热 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmThermalEnvironment.cpp`, `CosmVesselThermal.cpp` |
| 气动 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselAero.cpp` |
| 质量 / 惯量 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmInertia.cpp`, `CosmVesselActor.cpp`, `CosmVesselAssembler.cpp` |
| 刚体 / 姿态 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmRigidBody.cpp`, `CosmVesselDynamics.cpp`, `CosmAttitude.cpp` |
| 接触 / 约束 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmContact.cpp`, `CosmConstraintSolver.cpp` |
| 执行机构 / RCS | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmActuators.cpp`, `CosmRcs.cpp`, `CosmVesselRcs.cpp` |
| 起落架 / 降落伞 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmRecovery.cpp` |
| 结构 / 损伤 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmStructure.cpp`, `CosmDamage.cpp`, `CosmVesselDamage.cpp` |
| 多体 / 碎片碰撞 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmMultibody.cpp`, `CosmRigidBodyCollision.cpp`, `CosmRigidBodyCollisionSubsystem.cpp` |
| 近地 Chaos 桥 | `Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselActor.cpp`（`EnterChaosSurface` / `TickChaosSurface` / `SyncManualStateFromChaos`） |

> 说明：经验系数表、查表边界和特定关卡参数可能随标定更新，以上公式与当前实现结构一致；数值调参请以源码常量和对应设计文档为准。
