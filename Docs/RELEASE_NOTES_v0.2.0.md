# CosmFoundry v0.2.0 — 首个可运行 Release

> 发布日期：2026-12-02  
> 平台：Windows 10/11 x64  
> 引擎：Unreal Engine 5.8  
> 类型：Development Build（首个 Release 为与开发版视觉/HUD 一致，暂时使用 Development 配置；后续迁到 Shipping）

## 1. 下载内容

```text
CosmFoundry-v0.2.0-Win64.zip
```

解压后运行：

```text
Windows\CosmFoundry.exe
```

首次启动会加载程序化星球数据；`Content/CosmPlanetAssets` 已随包打入，不需要重新烘焙。

> 包内 `CosmFoundry.exe` 未做代码签名，Windows SmartScreen 可能提示“未知发布者”；选择“更多信息 → 仍要运行”即可。首次运行还可能弹出 Windows 防火墙提示；单机模式选择“允许”或“取消”都可以。

## 2. 本次 Release 包含

- 初始 Demo：日面赤道主基地 → VAB → LAUNCH → Y 切回基地视角；
- 动态日面赤道陆地选点（不放在海洋）；优先低地，实测 `lat=-2.000 lon=178.023 height=1340 m`，不再落在 4 km 荒原；
- 停机位改到机库正前方 apron，初始视角看到机库正面、发射台和地形，而不是机库侧墙；
- VAB 3D gizmo、节点/网格吸附、在发射台生成新飞行器；
- PQS 行星地形、海洋、球壳、飞行/着陆；
- rails / manual 双模式飞行与 SOI 切换；
- 按星球配置的时间加速：
  - 地面停稳：最高 1000×；
  - 大气层：4×；
  - 安全高度以上：1000×，自动 rails；
  - 恒星 SOI：最高 100000×；
- 多飞行器存档 schema 2（当前 Release 主要通过 `-CosmLoadSlot=` 读取；游戏内存档 UI 仍待做）；
- 3D 系统地图、飞行器菜单、目标标记；
- 轨道线与星球球体深度遮挡；
- 基地夜间灯光与 body-relative 机库锚定；
- 首发 Release 暂时保留开发期参数 HUD（左上角 `SKY` / `ORBIT` / `VESSEL` / `TERRAIN` / `FPS`），与开发版一致；
- v0.2.0 使用 Development 配置打包；后续会把参数 HUD 改为 Canvas/Slate 自绘后再切回 Shipping；
- 打包版 Demo 启动带重试：等待世界、飞行器和行星高度场就绪后再放置基地，避免落在海上/停留在 survey pawn；
- 打包时强制 cook 引擎地形顶点色、无光照网格和银河天空盒材质，修复 Release 地面回退成棋盘格、天空盒丢失的问题；
- 28/28 自动化测试通过。

## 3. 推荐启动方式

直接双击：

```text
Windows\CosmFoundry.exe
```

直接进入初始 Demo：

```powershell
.\Windows\CosmFoundry.exe -CosmDemoBase -CosmInfiniteFuel `
  -CosmStartBody=Foundry-1 -CosmStartAlt=120
```

单天体快速 QA：

```powershell
.\Windows\CosmFoundry.exe -CosmStartBody=Foundry-1 -CosmStartAlt=120
```

## 4. 初始 Demo 操作

```text
B       进入 VAB
LAUNCH  在发射台生成新飞行器
W/S     油门
Up/Down 俯仰
A/D     滚转
Q/E     偏航
Space   分级
T       SAS
Z       rails / manual
Y       把视角切回赤道基地（飞行器继续飞）
M       系统地图
Esc     退出/关闭界面
```

> 起飞后先垂直爬升，10 km 以上用 `Up/Down` 缓慢压杆做重力转弯；一直垂直飞会掉回大气层，再入时可能因过热损失第一级。

## 5. 验证基线

```text
Build:   CosmFoundry Win64 Development
Cook:    /Engine/Maps/Entry
Package: WindowsNoEditor / Windows
Tests:   28/28 Unreal Automation
Docs:    8 modules x 5 docs OK
```

运行包 smoke test：

```text
启动 → 初始基地 ready → B 进 VAB → LAUNCH → Y 返回视角
```

## 6. 已知限制

1. EVA 仍使用 local tile 临时桥，尚未完全迁移到 PQS。
2. 殖民地、任务、完整资源/电力网络仍是骨架。
3. 自动转移完整端到端有限点火回归仍在补。
4. 低空 horizon culling 仍受 focus→universe 坐标一致性限制。
5. 完整 4K 性能和全流程大气再入回归尚未系统验证。
6. 物理仍是 patched conics 单 SOI 二体，没有 n-body/拉格朗日点。

## 7. 校验

发布目录同时提供：

```text
CosmFoundry-v0.2.0-Win64.sha256
```

解压/运行前请用该 SHA256 校验 `CosmFoundry-v0.2.0-Win64.zip`。Hash 也会显示在 GitHub Release 页面；包内不写死 zip 的 hash，避免“改文档导致 hash 变化”的自引用问题。

> GitHub 的 tag 页面会自动附带 `Source code (zip)` / `Source code (tar.gz)`，那只是仓库源码，不是可运行游戏包；请下载 Release 资产里的 `CosmFoundry-v0.2.0-Win64.zip`（约 697 MB）。
