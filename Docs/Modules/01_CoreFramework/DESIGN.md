# 01 · Core Framework — 技术设计

> 状态：Beta  
> 关键代码：`Plugins/CosmCore/Source/CosmCore/`、`Source/CosmFoundry/Private/CosmSessionSubsystem.cpp`

## 1. 现状架构

```text
UCosmTimeSubsystem (WorldSubsystem, Tickable)
  └── UniverseTimeSec (double)
        ├── 天体 rails 位置 = f(UniverseTime)
        ├── 飞船 rails 状态 = f(UniverseTime)
        └── 时间倍率/锁定/上限

UCosmOriginSubsystem (WorldSubsystem, Tickable)
  ├── UniverseOriginM (double, m)
  ├── ToWorldCm(UniM)  = (UniM - UniverseOriginM) * 100
  ├── ToUniverseM(Cm)  = UniverseOriginM + Cm / 100
  ├── Frame Drag       = 跟随当前 SOI 天体的 rails 位移
  └── Rebase           = 焦点任一世界坐标轴达 50 km 时 SetNewWorldOrigin

UCosmosEventBusSubsystem
  ├── Channels: FName -> FCosmosEventNativeDelegate
  └── OnAnyEvent (Blueprint)

UCosmSessionSubsystem (GameInstanceSubsystem)
  ├── bSurfaceMode / SpaceTimeSec
  ├── FCosmLandingSite
  ├── ECosmHandoffMode + 飞行/燃料/级数/VAB
  └── 仅内存，不落盘
```

## 2. 坐标与帧

### 2.1 双坐标系

- **宇宙空间**：双精度米，惯性系，原点在恒星系统质心。所有长期状态、轨道、天体位置使用此坐标系。
- **UE 世界**：厘米，靠近世界原点浮点安全。渲染/物理 actor 的 `GetActorLocation()` 使用此坐标系。
- **体相对**：手动飞行积分使用 `ManualRelPosM` / `ManualRelVelMps`，避免绝对位置与已移动天体中心相减产生横向误差。

### 2.2 Frame Drag

每帧：

```text
DragDelta = FrameBodyUniM - LastFrameBodyUniM
UniverseOriginM += DragDelta
LastFrameBodyUniM = FrameBodyUniM
```

效果：世界参考系跟随当前 SOI 天体，行星在屏幕上保持固定，地表物体不会因行星公转被拖走。

轨道系统先解析本帧天体位置并选取 SOI 锚点，再驱动 frame drag 和 rebase，最后用同一帧的映射写入行星 Actor。PQS 视觉组件和碰撞组件共同继承该变换。

SOI 切换时：

```cpp
if (bFrameBodyValid && !(FrameBodyHandle == Handle))
{
    LastFrameBodyUniM = BodyUniM;   // 不把旧/新天体间距算成本帧 drag
}
```

### 2.3 Rebase

焦点世界坐标任一轴达到 `RebaseThresholdMeters = 50000 m`，且离地间隙允许时：

```text
NewOriginCm = round(OldOriginCm + FocusWorldCm)
ShiftCm = NewOriginCm - OldOriginCm
if World->SetNewWorldOrigin(NewOriginCm) succeeds:
    UniverseOriginM += ShiftCm / 100
```

不变量：

```text
ToWorldCm(x) before rebase - ShiftCm == ToWorldCm(x) after rebase
```

任何跨 rebase 的逻辑状态必须存 UniM 或体相对值，不能只存 WorldCm。

## 3. 时间

`UCosmTimeSubsystem` 是唯一时间源：

- `GetUniverseTime()`：double 秒。
- 预设倍率 `WarpRates`，自由倍率 `SetWarpRate`。
- `SetWarpLocked(true)`：手动/大气飞行强制 1×，但保留请求倍率。
- `SetWarpRateCap`：控制器按最近天体、接近速度、安全高度写上限。
- `AdvanceAndGetDelta(RealDeltaTime)`：返回本帧宇宙时间增量，供子系统使用。

禁止：

- 自动转移/任务路径直接 `SetUniverseTime` 跳时间。
- 多个子系统各自累加时间。
- 在 rails 状态之外缓存“当前时间”的副本。

## 4. 事件总线

C++：

```cpp
FDelegateHandle H = Bus->SubscribeNative(TEXT("Vessel.Staged"),
    FCosmosEventNativeDelegate::FDelegate::CreateUObject(...));
Bus->PublishSimple(TEXT("Vessel.Staged"), LocationUniM, 0.0, NewStage);
Bus->UnsubscribeNative(TEXT("Vessel.Staged"), H);
```

Blueprint：绑定 `OnAnyEvent`，按 `Event.EventName` 过滤。

当前缺口：频道名没有注册表/版本；建议后续增加 `CosmEventChannels.h` 常量和 schema 文档。

## 5. 会话与场景交接

`ACosmFoundryGameMode` 根据 `UCosmSessionSubsystem::bSurfaceMode` 启动太空层或独立地表层。`FCosmLandingSite` 是两层之间唯一共享的地形/气候记录。

Handoff 记录包括：

- `ECosmHandoffMode`：`None` / `LaunchToSpace` / `EntryToSurface`。
- `HandoffDirection` / `HandoffAltitudeM`。
- `HandoffFuelKg` / `HandoffStageFuelKg` / `HandoffStage`。
- `HandoffLocalPositionM` / `HandoffLocalVelocityMps` / 姿态轴。
- `VabConfig`。

这些字段是临时内存交接，不是存档格式。

### 5.1 持久化

`UCosmSaveGame` 保存 header + `Bodies[]` + `Player` + `Session`：

- `Header`：`format="cosmfoundry.save"`、`schema=1`、版本、UTC 时间、宇宙时间。
- `Bodies`：天体稳定名 + 父级相对 `FOrbitalElements`；不存 actor/指针。
- `Player`：飞船名、绝对 `UniPosM/UniVelMps`、姿态、rails/manual/sleep、级数、分级燃料、VAB。
- `Session`：landing + handoff + 星空光照，供跨世界恢复。

`UCosmSaveSubsystem` 写临时 slot 后 replace；`-CosmLoadSlot=` 在
玩家/飞船生成后 5 s 恢复。`CosmQuickSave` / `CosmQuickLoad` 等
Exec 在游戏内可用。

## 6. 失败模式

| 失败 | 现象 | 当前处理 | 后续 |
|---|---|---|---|
| SOI 切换把天体间距计入 drag | 行星/地形整体跳变 | `SetFrameBody` handle 比较 + 重置 last | 加自动化回归 |
| Rebase 时逻辑状态存 WorldCm | 物体瞬移/漂移 | 约定存 UniM；手动飞行存体相对 | 加静态检查/测试 |
| 时间跳变 | 轨道/自动转移不一致 | 自动转移主路径移除 `SetUniverseTime` | 全项目审计旧调试命令 |
| 地表/太空双层并存 | 会话状态分叉 | `UCosmSessionSubsystem` 内存桥 | 统一会话模型 + 存档 |
| 事件频道拼写错误 | 订阅永远收不到 | 无 | 频道常量 + 启动校验 |

## 7. 验证方式

- 构建：`Scripts/Build/Build.ps1`
- 自动化：`CosmFoundry.Arch.TraceCapture`（已有）
- 建议新增：
  - `CosmFoundry.Core.OriginRoundTrip`：`ToWorldCm(ToUniverseM(x))` 往返。
  - `CosmFoundry.Core.FrameDragSoiHandoff`：handle 变化不产生 drag 脉冲。
  - `CosmFoundry.Core.WarpLockRestore`：锁定/解锁恢复请求倍率。
- 手工：`Saved/Logs` 中 `CosmVis`、`CosmAuto`、`CosmTouchdown` 关键字。

## 8. 设计决策

1. **双坐标系不可合并**：UE 世界浮点精度无法直接承载 2,000 km 星球 + 天文单位距离。
2. **Frame drag 优先于频繁 rebase**：保持行星固定，减少地形组件重定位。
3. **Rebase 阈值 20 km**：在浮点安全与重定位开销之间取平衡。
4. **Session 先内存后存档**：当前目标是单次运行内跨世界交接，不承诺持久化。
