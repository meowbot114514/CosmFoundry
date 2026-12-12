# PlayerController 拆分与 UI/输入解耦方案

> 状态：**Phase 1 已实施并验证，Phase 2 待执行**
> 基线：`main` @ `783ea25`（2026-12-12）
> 目标：把 `ACosmPlayerController` 从 God Object 降为薄控制器，按领域拆分状态、输入、UI、命令和交接流程。
> 相关文档：[玩家飞行助手设计](../Modules/07_FlightControl/DESIGN.md)、[架构总览](../ARCHITECTURE.md)、[开发约定](../CONVENTIONS.md)

---

## 0. 一句话交接

当前 `ACosmPlayerController` 同时承担输入、相机、飞行、转移、着陆、交会、RCS、地图、殖民地、VAB、HUD、通知和 94 个控制台命令。下一步**不要继续加功能**，先按本文 Phase 1 拆出 **Dev/QA 命令、输入路由、相机**，再做地图、UI、地表交接和飞控领域拆分。

**下一位执行者只做 Phase 1，不要一次拆完。**

---

## 1. 硬性约束

以下规则优先于个人实现偏好：

1. **行为不变**：拆分提交不得改变键位、UI 文案、任务状态机、存档格式和已有回归结果。
2. **状态单一归属**：同一份状态只能有一个 owner；不允许 Controller 和子系统各存一份。
3. **一次一个领域**：一个 PR 只拆一个域；不要同时改地图、UI 和飞控。
4. **保持公共入口**：测试、控制台、UI 仍在调用的 `Cosm*` 函数不能直接删除；先加转发，再迁移。
5. **每阶段必须绿**：构建、全量编辑器、玩法基线、飞行回归、渲染 Swarm 组至少保持当前结果。
6. **不先做 UMG 重写**：保留 Slate；本方案不是视觉重做。
7. **不改存档 schema**：当前世界存档 schema 5；UI 偏好存本机设置，不进世界存档。
8. **遇到并发改动先停**：`CosmPlayerController.cpp/.h` 是高频冲突文件；如果工作区有其他人未提交的同文件改动，先同步/协调，不要覆盖。

---

## 2. 当前基线（2026-12-12）

### 2.1 体量

| 文件 | 行数 |
|---|---:|
| `Source/CosmFoundry/Private/CosmPlayerController.cpp` | **13,231** |
| `Source/CosmFoundry/Public/CosmPlayerController.h` | **826** |
| `Source/CosmFoundry/Private/CosmPlayerControllerEva.cpp` | **253** |

`CosmPlayerController.cpp` 是 game 模块最大文件，约为第二大 `CosmVabSubsystem.cpp`（4,592 行）的 2.9 倍。

### 2.2 复杂度

| 指标 | 当前值 |
|---|---:|
| 成员函数定义 | **304** |
| `UFUNCTION(Exec)` | **94** |
| 头文件状态/组件/配置成员 | **约 203** |
| `GetSubsystem<...>()` 调用 | **195** |
| 使用到的子系统类型 | **12** |
| `#include` | **约 80** |
| `CosmShowMessage` | **244** |
| `SNew(...)` | **104** |
| `FString::Printf` | **99** |
| `AddAction(...)` | **56** |
| 历史提交触及次数 | **51** |

> 统计方式：`Get-Content | Measure-Object -Line`，函数/关键字用 `Select-String`。数字用于判断趋势，不作为精确 KPI。

### 2.3 最长函数

| 函数 | 行数 |
|---|---:|
| `UpdateSeamlessSurfaceMap` | **806** |
| `CreateVirtualControlPanel` | **786** |
| `Tick` | **412** |
| `CosmColonyShowcase` | **361** |
| `BeginPlay` | **348** |
| `CosmSignalRadarDemo` | **288** |
| `CreateFlightHud` | **269** |
| `OnLandOnSurface` | **269** |
| `UpdateWarpSafety` | **227** |
| `UpdateAtmosphereForAltitude` | **219** |
| `OpenMapBodyMenu` | **201** |
| `UpdateMissionFlow` | **197** |

### 2.4 当前测试基线

| 测试 | 结果 |
|---|---|
| `CosmFoundryEditor` 构建 | 通过 |
| `CosmFoundry` 全量编辑器 | **85/85** |
| `CosmFoundry.Baseline` | **22/22** |
| `CosmFoundry.Flight` | **18/18** |
| `CosmFoundry.Rendered + Swarm` | **5/5** |
| `CosmFoundry.Signal` | **8/8** |

---

## 3. 问题定义

### 3.1 God Object

Controller 同时拥有：

- 输入映射和模式
- 相机
- 飞船控制
- 节点/转移/任务
- 着陆/再入
- 交会/对接/RCS
- 地图
- 殖民地
- VAB
- HUD/面板/通知
- Demo/QA/压力测试命令
- 存档/读档入口

### 3.2 状态重复

Controller 保存节点、任务、着陆、VAB、地图、殖民地等状态，子系统和 UI 也各自保存。两份状态不同步会导致：

- UI 显示任务已开始，飞控没有执行；
- 地图关闭后控制权回错船；
- 殖民地面板显示旧状态；
- 读档后任务阶段和 UI 不一致。

### 3.3 模式用 bool 拼

当前至少存在：

```cpp
bMapMode
bVabMode
bSurfaceWorld
bEvaMode
bColonyScreenOpen
```

这些 bool 可以组合出非法状态。应改为显式模式栈。

### 3.4 超长函数

`UpdateSeamlessSurfaceMap` 806 行和 `CreateVirtualControlPanel` 786 行并不是“复杂算法”，而是**多个领域被塞进一个函数**，无法单测和 review。

### 3.5 Exec 面过大

94 个 `Exec` 同时包含：

- 正常玩法入口
- Dev/QA
- Demo
- 压力测试
- 调试传送/轨道修改

控制台命令没有独立生命周期，也无法按权限/构建配置裁剪。

---

## 4. 目标架构

```text
ACosmPlayerController（薄）
├── UCosmInputRouterComponent
├── UCosmCameraRigComponent
├── UCosmFlightModeComponent
│   ├── UCosmManeuverController
│   ├── UCosmTransferController
│   ├── UCosmLandingController
│   └── UCosmDockingController
├── UCosmMapModeComponent
├── UCosmColonyModeComponent
├── UCosmVabModeComponent
├── UCosmSurfaceTransitionComponent
├── UCosmUIControllerComponent
└── UCosmDevCommands / UCosmCheatManager
```

### 4.1 保留在 Controller 的职责

- `BeginPlay` / `EndPlay`
- `Possess` / `UnPossess`
- `SetupInputComponent` 和输入转发
- ViewTarget / CameraManager 切换
- 顶层模式切换
- 对 GameMode / Session 的少量接口
- 对外 facade：

```cpp
void OpenMap();
void CloseMap();
void OpenColony(FCosmBodyHandle Body);
void CloseColony();
void EnterVab();
void ExitVab();
void StartTransfer(FCosmBodyHandle Target);
void CancelTransfer();
```

### 4.2 目标指标

| 指标 | 当前 | 目标 |
|---|---:|---:|
| `CosmPlayerController.cpp` 行数 | 13,231 | **< 2,500** |
| 控制器成员函数 | 304 | **< 40** |
| 控制器状态成员 | ~203 | **< 30** |
| 控制器 Exec | 94 | **0**（移入 DevCommands） |
| 最长函数 | 806 | **< 150** |
| 控制器 `GetSubsystem` | 195 | **< 20** |
| 控制器 `SNew` | 104 | **0** |
| 控制器 include | ~80 | **< 20** |
| 模式 bool | 5+ | **1 个模式栈** |

---

## 5. 状态归属矩阵

| 领域 | 状态唯一 owner | Controller 只做什么 |
|---|---|---|
| 飞行模式/相机 | `UCosmCameraRigComponent` | `Possess`、ViewTarget |
| 节点/点火 | `UCosmFlightControlSubsystem` | 接收命令、转发 |
| 转移/任务 | `UCosmFlightControlSubsystem` / `CosmTransferPlanner` | 打开计划、显示进度 |
| 着陆/再入 | `UCosmFlightControlSubsystem` / `AVessel` | 启动/取消、显示原因 |
| 交会/对接/RCS | `AVessel` / `UCosmFlightControlSubsystem` | 目标选择、UI 入口 |
| 地图 | `ACosm3DMapPawn` | `OpenMap/CloseMap` |
| 殖民地 | `UCosmColonySubsystem` | `OpenColony/CloseColony` |
| VAB | `UCosmVabSubsystem` | `EnterVab/ExitVab` |
| 地表/EVA 交接 | `UCosmSessionSubsystem` / `UCosmPlanetSceneSubsystem` | 切换模式、恢复控制 |
| UI 面板/HUD | `UCosmUIControllerComponent` | 只调用 UI facade |
| Dev/QA 命令 | `UCosmDevCommands` | 无业务逻辑 |

**原则：Controller 不持有业务状态；它只持有“当前模式”和“当前 UI 入口”。**

---

## 6. 组件契约

### 6.1 模式组件

```cpp
class UCosmPlayerModeComponent : public UActorComponent
{
public:
    virtual void EnterMode(ACosmPlayerController& Controller);
    virtual void ExitMode(ACosmPlayerController& Controller);
    virtual void TickMode(float DeltaTime);
    virtual bool HandleInput(const FInputActionValue& Value);
    virtual bool HandleConsoleCommand(const FString& Command);
    virtual FString GetModeName() const;
};
```

模式栈：

```cpp
enum class ECosmPlayerMode
{
    Flight,
    Map,
    Colony,
    Vab,
    Surface,
    Eva
};

TArray<UCosmPlayerModeComponent*> ModeStack;
UCosmPlayerModeComponent* ActiveMode;
```

要求：

- 打开地图/殖民地/VAB 时 push 模式；
- 关闭时 pop，并恢复上一个模式的输入、相机、焦点；
- 不允许同时存在两个 active 模式；
- 每个模式有 enter/exit 回归测试。

### 6.2 输入路由

`UCosmInputRouterComponent`：

- 负责 Enhanced Input Mapping Context 或现有 `AddAction` 的集中注册；
- 区分 Flight / Map / Colony / Vab / Surface 输入上下文；
- 文本输入框有焦点时屏蔽快捷键；
- `0` 只打开飞行面板，不穿透到地图/殖民地；
- 所有模式共用一份“UI 捕获”判断，而不是散落的 `IsSlateTextInputFocused`。

### 6.3 UI 控制器

`UCosmUIControllerComponent`：

- 管理 widget stack（飞行面板、VAB、殖民地、地图 overlay）；
- 管理通知队列，替代 244 处 `CosmShowMessage`；
- 保存用户偏好：上次页签、折叠状态、仪表字段；
- 不直接查玩法子系统，使用 ViewModel。

### 6.4 Dev 命令

`UCosmDevCommands`（或 `UCosmCheatManager`）：

- 迁移 94 个 `Exec` 中所有 Dev/QA/Demo/Stress 命令；
- 正常玩法命令保留在 Controller facade，内部转发到飞控/子系统；
- 控制台命令名保持不变；
- 如果测试直接调用 `Exec`，先加转发，再迁移实现。

---

## 7. 分阶段实施

### Phase 0：基线 + 特征测试（必须先做）

目标：在搬代码前固定行为。

任务：

- [ ] 记录当前构建/测试结果。
- [ ] 增加或确认以下回归：
  - 打开/关闭地图后 pawn、相机、焦点、时间倍率恢复。
  - 进入/退出 VAB 后控制权回到正确船只。
  - 打开/关闭殖民地后输入和相机恢复。
  - 转移/节点执行中切换地图，任务不中断。
  - 对接状态下打开地图/殖民地，退出后控制回到主船。
  - 文本输入框有焦点时，数字快捷键不穿透。
- [ ] 用 `git log -- CosmPlayerController.cpp` 标记热点提交。

验收：

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Flight
.\Scripts\Test\RunTests.ps1 -RenderedGame -TestFilter 'CosmFoundry.Rendered+CosmFoundry.Baseline.Swarm'
```

当前应保持 85/85、22/22、18/18、5/5。

回滚：纯测试提交，无回滚风险。

---

### Phase 1：Dev/QA 命令 + 输入 + 相机（低风险，先做）

目标：把 Controller 最外层、最独立的部分拿掉。

#### 1A `UCosmDevCommands`

迁移：

- `CosmColonyDemo` / `CosmColonyShowcase` / `CosmSignalRadarDemo`
- `CosmSignalSatelliteStress` / `CosmSignalSatelliteClear`
- `CosmDemoExperience`
- `CosmReentryTest`
- `CosmTravel1km` / `CosmTravel10km` / `CosmFlyerHigh`
- `CosmArchDump` / `CosmArchFreeze`
- `CosmSwarm*` 调试命令
- 其他 `Dev/QA/Demo/Stress` Exec

策略：

- 先新建 `UCosmDevCommands` 并保留同名函数；
- Controller 的旧 `Exec` 只转发到 `DevCommands`；
- 下一阶段再删除旧转发，避免测试/控制台立刻断。

验收：

- 94 个命令名不变；
- 控制台逐个 smoke；
- 构建/测试仍绿。

#### 1B `UCosmInputRouterComponent`

迁移：

- [ ] `RegisterDefaultMappings`（112 行）
- [ ] 56 个 `AddAction`
- [ ] UI focus / text input 判断
- [ ] 数字键、`0`、`6/7/8/9` 的冲突规则

验收：

- 飞行、地图、VAB、殖民地各自输入不穿透；
- 文本输入框获得焦点时数字键不触发；
- 地图关闭后控制权/相机恢复。

#### 1C `UCosmCameraRigComponent`

迁移：

- [x] `UpdateAnchoredCamera`
- [x] `CycleCameraViewMode`
- [x] `RefreshCameraMode`
- [x] `ApplyCameraInputMode` 由输入路由负责 Slate 焦点、光标和面板状态
- [x] `AimAnchoredCameraAt`
- [x] `DrawSurfaceSiteMarker`

验收：

- 地面/轨道/地图/ EVA 相机切换与当前一致；
- 不改变相机 lag、clamp、zoom 行为。

Phase 1 完成后目标：Controller 减少 **1,500–2,500 行**。

---

### Phase 2：地图模式

迁移到 `UCosmMapModeComponent`：

- `OpenMapMode` / `CloseMapMode`
- `HandleMapClickAtCursor`
- `OpenMapBodyMenu` / `OpenMapVesselMenu`
- `OpenMapVesselPicker` / `ChooseMapVesselMarker`
- `HitTestVesselMarkerAtScreen` / `HitTestSwarmAtScreen`
- 地图输入、缩放、焦点、时间倍率

保留：

- `ACosm3DMapPawn`（地图场景）
- `ACosmSystemMapHUD`（地图 HUD）
- `ACosmPlayerController::OpenMap()` / `CloseMap()` facade

验收：

- 地图打开/关闭后控制权、相机、origin、时间倍率恢复；
- 重叠标点候选菜单正常；
- 10k swarm 地图不退化；
- `CosmFoundry.Rendered.MapVesselMenu` 通过。

---

### Phase 3：UI Shell + 飞行面板

迁移：

- `CreateVirtualControlPanel`（786 行）→ `SCosmFlightPanel`
- `CreateFlightHud`（269 行）→ `SCosmFlightHud`
- `CreateDevConsoleOverlay`（110 行）→ `SCosmDevConsole`
- `OpenColonyScreen` / `CloseColonyScreen` 的 UI 入口 → `UCosmUIControllerComponent`
- VAB/Colony 的 UI 入口由各自 mode component 承接

要求：

- Controller 不再直接 `SNew`；
- 面板使用 ViewModel + revision，不每帧拼字符串；
- 调试按钮收进 Dev Mode；
- 保留 `0` 打开面板的行为。

验收：

- 飞行面板、VAB、殖民地打开/关闭正常；
- HUD 不遮挡、不重复创建；
- 全量编辑器 85/85。

---

### Phase 4：地表/太空交接

迁移到 `UCosmSurfaceTransitionComponent`：

- `UpdateSeamlessSurfaceMap`（806 行）
- `OnLandOnSurface` / `IssueEntryHandoff`
- `UpdateAtmosphereForAltitude`
- `UpdateAtmosphericEntry`
- EVA / 火箭 / 测绘飞机切换
- surface/space 场景交接

拆分建议：

```text
UCosmSurfaceTransitionComponent   // 模式和生命周期
UCosmEntryReentryController       // 再入/大气
UCosmEvaTransitionController      // EVA 上下船
UCosmLandingController            // 着陆
```

验收：

- 地表/太空往返不丢船、不丢燃料/分级；
- PQS/shell 交接、origin、相机一致；
- `CosmFoundry.Baseline.LandingAndEva`、`CrossWorldFlight` 通过。

---

### Phase 5：飞控领域

按状态机拆：

| 组件 | 负责 | 保持不变的算法 |
|---|---|---|
| `UCosmManeuverController` | 节点队列、warp、有限点火 | `UCosmFlightControlSubsystem` |
| `UCosmTransferController` | 转移规划、窗口、固定任务 | `CosmTransferPlanner` / `CosmAutoTransfer` |
| `UCosmLandingController` | 着陆预测、软着陆 | `CosmLandingGuidance` |
| `UCosmDockingController` | 交会、对接、RCS 编排 | `CosmRendezvousGuidance` / `AVessel` |

原则：

- 算法不要搬进 Controller；
- Controller 只调用飞控/子系统；
- 任务状态只保存一份在飞控；
- 读档恢复逻辑仍由飞控负责。

验收：

- `CosmFoundry.Flight` 18/18；
- `CosmFoundry.Baseline` 22/22；
- 对接、换船、读档、地图切换全部通过。

---

### Phase 6：清理

- [ ] 删除 Controller 里的旧 bool：`bMapMode`、`bVabMode`、`bSurfaceWorld`、`bEvaMode`、`bColonyScreenOpen`
- [ ] 删除重复的任务/地图/UI 状态
- [ ] 删除 legacy transfer 执行路径
- [ ] 删除旧 local-tile fallback 注释/死代码（确认仍有用再删）
- [ ] 删除临时 `TEMP CONTROLS` 调试区
- [ ] 把 94 个 Exec 分为：正式命令 / Dev 命令
- [ ] 更新 README、Drift/Architecture、模块 STATUS/TESTS
- [ ] 重新统计行数并记录

目标：

```text
CosmPlayerController.cpp < 2,500 行
成员函数 < 40
状态成员 < 30
Exec = 0
```

---

## 8. 第一个 PR 的执行提示

> **只做 Phase 1A + 1B，不碰地图/UI/飞控。**

### 分支

```powershell
git switch main
git pull --ff-only
git switch -c refactor/pc-phase1-commands-input
```

### 范围

允许：

- 新建 `UCosmDevCommands`
- 新建 `UCosmInputRouterComponent`
- Controller 中增加转发
- 测试/文档

不允许：

- 改 UI 布局
- 改地图/殖民地/飞行状态机
- 改存档 schema
- 删除任何 `Cosm*` 命令名
- 改动 `Cosm3DMapPawn` / `CosmSystemMapHUD` 的行为

### 完成条件

- [x] 构建通过
- [x] `CosmFoundry` 85/85
- [x] `CosmFoundry.Baseline` 22/22
- [x] `CosmFoundry.Flight` 18/18
- [x] 控制台命令 smoke：`CosmColonyDemo`、`CosmSignalRadarDemo`、`CosmDemoExperience`、`CosmReentryTest`
- [x] Controller 行数下降至少 1,000 行
- [x] 没有任何现有 `Exec` 名称消失

### 提交信息

```text
refactor(player): extract dev commands and input routing
```

### 停止条件

遇到以下情况先停，不要继续扩大 PR：

- `CosmPlayerController.cpp` 有其他人未提交改动；
- 测试基线从 85/85、22/22、18/18 下降；
- 需要改存档 schema；
- 需要删除公共 `Cosm*` 函数；
- 需要改地图/殖民地/飞控行为才能继续。

### 2026-12-12 实施记录

- Phase 1A 将 19 个 Dev/QA 命令的实现迁到 `UCosmDevCommands`，由该组件管理 Demo 和 Swarm 测试定时器。Controller 保留 94 个原有 Exec 声明和同名 C++ 入口。
- Phase 1B 将默认键位、动作和轴绑定、Slate 文本焦点判断迁到 `UCosmInputRouterComponent`。现有动作优先级和生命周期入口沿用原实现。
- 按 §2 的统计口径，`CosmPlayerController.cpp` 从 13,231 行降至 11,684 行。新增 `CosmFoundry.PlayerController.DevCommands` 和 `CosmFoundry.PlayerController.InputTextFocus` 校验命令分发、定时流程清理和输入焦点。
- Win64 Development Editor 构建通过。编辑器 85/85、玩法基线 22/22、飞行 18/18。离屏组通过原有 5 项和新增 2 项，包含 10,000 艘卫星地图回归。

Phase 1C 将锚定相机的模式、角度、朝向计算和地表标记移至 `UCosmCameraRigComponent`。Controller 保留视图交接和原有帧内调用顺序。相机与飞船控制相关的 Slate 输入模式由现有输入路由组件处理。按 §2 的统计口径，主文件进一步降至 11,307 行，Phase 1 累计减少 1,924 行。

`CosmFoundry.PlayerController.CameraModes` 通过现有切换入口检查 Free、Orbital、Chase 和 Auto，验证俯仰上限以及地图往返后恢复飞船、视角、原点焦点与时间倍率。

Phase 1C 的 Win64 Development Editor 构建通过。编辑器 85/85、玩法基线 22/22、飞行 18/18、离屏 8/8，其中离屏包含原有 5 项和 Phase 1 新增 3 项。

---

## 9. 技术债登记表

| ID | 债务 | 证据 | 风险 | 处理阶段 |
|---|---|---|---|---|
| TD-01 | God Object | 13,231 行、304 函数、203 状态 | 任何改动互相影响 | Phase 1–6 |
| TD-02 | 超长函数 | `UpdateSeamlessSurfaceMap` 806、`CreateVirtualControlPanel` 786、`Tick` 412 | 无法 review/测试 | Phase 3–4 |
| TD-03 | 状态重复归属 | 节点/任务/着陆/地图状态在 Controller 和子系统各一份 | UI 与飞控不同步 | Phase 2/5 |
| TD-04 | bool 模式组合 | `bMapMode`/`bVabMode`/`bSurfaceWorld`/`bEvaMode` | 非法状态、输入穿透 | Phase 2/6 |
| TD-05 | Exec 面过大 | 94 个 `UFUNCTION(Exec)` | QA/Demo 混入正式接口 | Phase 1A 已拆出 19 个命令实现，兼容入口保留 |
| TD-06 | 子系统强耦合 | 195 次 `GetSubsystem`、12 类子系统 | 难测试、难替换 | Phase 1–5 |
| TD-07 | include 爆炸 | ~80 个 include | 编译耦合 | Phase 1–6 |
| TD-08 | UI 构建在 Controller | 786 + 269 + 110 行，104 次 `SNew` | UI 无法独立迭代 | Phase 3 |
| TD-09 | 输入硬编码 | 56 个 `AddAction`、`ForceRebuildKeymaps` | 难重绑定/手柄 | Phase 1B 已集中现有键位和绑定 |
| TD-10 | 通知分散 | 244 次 `CosmShowMessage` | 消息覆盖、无分类 | Phase 3 |
| TD-11 | 遗留路径 | legacy transfer、local-tile fallback、TEMP CONTROLS | 读代码无法判断有效路径 | Phase 6 |
| TD-12 | 测试不均 | 94 Exec/300 函数，玩法测试只覆盖主路径 | 重构缺安全网 | Phase 0 起 |
| TD-13 | 字符串/样式硬编码 | 大量 `TEXT()`、颜色、字号 | 本地化/DPI/可访问性 | Phase 3 |
| TD-14 | 临时功能生产化 | `CosmColonyShowcase`、`CosmSignalRadarDemo` 等 | 正式 UI 与 QA 混淆 | Phase 1/6 |

---

## 10. 测试矩阵

### 每次提交

```powershell
.\Scripts\Build\Build.ps1 -Target CosmFoundryEditor -Configuration Development -UseUBA
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry
```

### 玩法/飞行/地图

```powershell
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Flight
.\Scripts\Test\RunTests.ps1 -RenderedGame -TestFilter 'CosmFoundry.Rendered+CosmFoundry.Baseline.Swarm'
```

### 手动验收

- `0` 打开飞行面板，切页签，关闭后控制恢复。
- `M` 打开/关闭地图，船只控制、相机、时间倍率恢复。
- `Q` 打开/关闭殖民地，输入和相机恢复。
- 进入/退出 VAB，控制权回到正确船。
- 对接状态下打开/关闭地图/殖民地，退出后回到主船。
- 文本输入框有焦点时，数字键不触发飞行命令。

### UI/性能

- 8k/10k swarm 地图打开，标点/轨道/信号线不退化。
- 飞行面板打开时帧时间不明显上升。
- 面板隐藏时 Slate Tick 接近空闲。

---

## 11. 风险与陷阱

1. **`CosmPlayerController.cpp` 是并发热点**
   拆分前先 `git status`，不要覆盖其他人未提交改动。

2. **Exec 可能被测试直接调用**
   先保留同名转发，不要直接删函数；确认所有测试/控制台入口后再删。

3. **状态迁移不是搬代码**
   如果 Controller 和子系统都保留状态，问题只会变成两份不同步。

4. **地图/殖民地/VAB 的 UI 与 Pawn 生命周期**
   关闭时要恢复 `PreColonyPawn` / `PreMapPawn`，并处理对接主船；不要只把窗口关掉。

5. **读档恢复**
   飞控任务、检查点、飞行记录由现有子系统负责；拆分不能改变存档 schema 或恢复顺序。

6. **输入冲突**
   `0`、`6/7/8/9`、数字键与文本输入框、地图菜单、殖民地视图都有冲突；输入路由必须集中处理。

7. **相机/Origin**
   相机组件不能直接改 world origin；origin 仍由 `UCosmOriginSubsystem` 拥有。

8. **不要用“大爆炸重构”**
   按 Phase 逐步迁移，每步保持可运行。

---

## 12. 非目标

- 不做 UMG 全量迁移。
- 不做视觉重设计。
- 不新增玩法功能。
- 不修改世界存档 schema 5。
- 不把飞控/轨道算法搬进 UI。
- 不处理多人/网络同步。
- 不在本方案内重写殖民地经济或 VAB 装配。

---

## 13. 完成定义

全部满足才算完成：

- [ ] `CosmPlayerController.cpp` < 2,500 行
- [ ] 成员函数 < 40
- [ ] 状态成员 < 30
- [ ] Controller 上 0 个业务 `Exec`
- [ ] 模式栈替代 bool 组合
- [ ] 地图/殖民地/VAB/飞行面板各自有独立 UI 入口
- [ ] 244 处 `CosmShowMessage` 收敛到通知队列
- [ ] `CosmFoundry` 85/85
- [ ] `CosmFoundry.Baseline` 22/22
- [ ] `CosmFoundry.Flight` 18/18
- [ ] `CosmFoundry.Rendered + Swarm` 5/5
- [ ] README / 模块 STATUS/TESTS 更新
- [ ] 技术债登记表中 P0/P1 项全部关闭

---

## 附录 A：当前最长函数清单

```text
UpdateSeamlessSurfaceMap       806
CreateVirtualControlPanel      786
Tick                           412
CosmColonyShowcase             361
BeginPlay                      348
CosmSignalRadarDemo            288
CreateFlightHud                269
OnLandOnSurface                269
UpdateWarpSafety               227
UpdateAtmosphereForAltitude    219
OpenMapBodyMenu                201
UpdateMissionFlow              197
```

## 附录 B：当前统计复现命令

```powershell
# 行数
(Get-Content Source/CosmFoundry/Private/CosmPlayerController.cpp | Measure-Object -Line).Lines
(Get-Content Source/CosmFoundry/Public/CosmPlayerController.h | Measure-Object -Line).Lines

# Exec 数
(Select-String -Path Source/CosmFoundry/Public/CosmPlayerController.h -Pattern 'UFUNCTION\(Exec\)' | Measure-Object).Count

# 函数数
(Select-String -Path Source/CosmFoundry/Private/CosmPlayerController.cpp -Pattern 'ACosmPlayerController::[A-Za-z0-9_]+\s*\(' | Measure-Object).Count

# 子系统调用
Select-String -Path Source/CosmFoundry/Private/CosmPlayerController.cpp -Pattern 'GetSubsystem<'
```

---

## 14. 交接提示（给下一位执行者）

**先读第 0、1、7、8、13 节。**

第一步只做：

```text
refactor/pc-phase1-commands-input
  - UCosmDevCommands
  - UCosmInputRouterComponent
  - Controller 转发
  - 构建 + 85/85 + 22/22 + 18/18
```

不要在这一步：

```text
改地图
改 UI 布局
改飞行状态机
改存档
删除任何 Cosm* 命令名
```

如果 Phase 1 完成，再按 Phase 2 → 3 → 4 → 5 → 6 推进。
每个 Phase 结束都重新跑第 10 节测试，并更新第 9 节债务表。