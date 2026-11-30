# 08 · Agent & Evaluation — 技术设计

> 状态：Planned  
> 目标落点：`Plugins/CosmAgent`（环境/任务/评分/回放）+ `Plugins/CosmEval`（headless/协议）

## 1. 总体架构

```text
External Agent (Python/C++)
        ↕  protocol (JSON/msgpack, versioned)
CosmAgent Environment
  ├── Reset(seed, task_id) -> Observation
  ├── Step(Action) -> Observation, Reward, Done, Info
  ├── Task registry
  ├── Reward/Score
  └── Recorder
        ↕  commands (no direct state writes)
CosmFoundry simulation
  ├── CosmCore (time/origin)
  ├── CosmOrbital (bodies/SOI)
  ├── CosmVessel (flight)
  ├── CosmPlanetary (terrain)
  └── CosmResources
```

## 2. 观测

建议 schema：

```json
{
  "schema": 1,
  "time_sec": 0.0,
  "focus": {
    "body": "Foundry-1",
    "altitude_m": 160000.0,
    "radius_m": 2000000.0,
    "lat_deg": 0.0,
    "lon_deg": 0.0
  },
  "orbit": {
    "parent": "Foundry-1",
    "a_m": 2160000.0,
    "e": 0.0,
    "i_deg": 0.0,
    "lan_deg": 0.0,
    "argp_deg": 0.0,
    "nu_deg": 0.0
  },
  "vessel": {
    "mass_kg": 12000.0,
    "fuel_kg": 5000.0,
    "throttle": 0.0,
    "stage": 0,
    "sas": "Off",
    "dv_remaining_mps": 3200.0
  },
  "target": {
    "body": "Ceria",
    "distance_m": 0.0,
    "relative_speed_mps": 0.0,
    "phase_deg": 0.0
  },
  "resources": { "LFO": 5000.0, "ElectricCharge": 100.0 },
  "flags": { "landed": false, "in_atmosphere": false, "warp": 1.0 }
}
```

规则：

- 单位固定（m、m/s、kg、s、deg）。
- 坐标系固定（体相对/惯性系明确）。
- 新增字段只增不改；删除/改语义升 `schema`。

## 3. 动作

建议离散 + 连续混合：

```json
{
  "schema": 1,
  "throttle": 0.0,
  "pitch": 0.0,
  "yaw": 0.0,
  "roll": 0.0,
  "stage": false,
  "sas": "Off",
  "warp": 1,
  "node": {
    "create": false,
    "prograde_mps": 0.0,
    "normal_mps": 0.0,
    "radial_mps": 0.0,
    "time_sec": 0.0
  }
}
```

约束：

- 动作经过限幅/速率限制，不允许瞬移。
- `stage`/`node.create` 是边沿触发，不是持续真。
- 非法动作返回 `info.invalid_action`，不崩溃。

## 4. 任务与评分

```cpp
struct FCosmTaskDef
{
    FName Id;
    FString Description;
    FCosmObservation Init;
    TFunction<bool(const FCosmObservation&)> IsSuccess;
    TFunction<bool(const FCosmObservation&)> IsFailure;
    double MaxTimeSec;
    FCosmScoreWeights Weights;
};
```

示例任务：

| Task | 成功 | 失败 |
|---|---|---|
| `orbit_insertion` | 近地点 > 大气顶，e < 0.1 | 坠毁/燃料耗尽/超时 |
| `transfer_to_moon` | 进入目标 SOI，捕获 e < 1 | 逃逸/撞击/超时 |
| `land_site` | 着陆速度 < 阈值，位置误差 < 阈值 | 坠毁/翻倒/超时 |
| `return_home` | 回到母星 SOI/地面 | 逃逸/坠毁/超时 |

评分：

```text
score = success
      + w_fuel * fuel_fraction
      + w_time * time_fraction
      + w_precision * precision
      - w_safety * unsafe_events
```

## 5. 回放

记录：

```text
header: game_version, schema, seed, task_id, fixed_dt
frames: time, observation, action, events
```

回放：

- 用同一 `seed`/`task`/`dt` 重建；
- 逐步 `Step`，比较观测容差；
- 事件（分级/SOI/着陆/失效）必须一致。

## 6. Headless

```text
UnrealEditor-Cmd.exe <project> -game -nullrhi -unattended -ExecCmds="CosmAgent.Run ..."
```

或独立 `CosmAgentServer` 进程：

- 固定步长（如 1/60 s）。
- 无渲染/无音频/无 UI。
- 可并行多环境（每进程一 world）。
- 结果写 JSON/CSV。

## 7. 与现有代码的接入点

| 现有 | 接入方式 |
|---|---|
| `UCosmTimeSubsystem` | `SetWarpRate` / `AdvanceAndGetDelta`；Agent 不直接写时间 |
| `AVessel` | 通过 `SetVirtualThrottleAxis` / `SetVirtualAttitude` / `StageVessel` / `SetSasMode` |
| `UCosmOrbitSubsystem` | 只读观测（天体/轨道/SOI） |
| `FCosmManeuverNode` | 通过控制器/节点接口创建/执行 |
| `ACosmPlayerController` | 逐步拆出 `ICosmFlightCommand`，Agent 不直接依赖控制器 |
| `UCosmSessionSubsystem` | Reset 时设置场景/着陆点/VAB |

## 8. 失败模式

| 失败 | 现象 | 处理 |
|---|---|---|
| 观测字段漂移 | Agent 训练/评测失效 | schema 版本 + 兼容层 |
| 动作绕过物理 | teleport/无限燃料 | 只允许公开动作接口；审计 cheat |
| 非确定性 | 回放不一致 | 固定 dt/顺序/种子 |
| UI 依赖 | headless 失败 | 环境不创建 HUD/Widget |
| 多环境资源竞争 | 崩溃/串数据 | 每进程一 world；无全局可变状态 |

## 9. 分阶段

1. **P0**：`CosmAgent` 插件骨架、观测/动作 schema、`Reset/Step`、headless runner。
2. **P0**：任务 `orbit_insertion`、`land_site`，成功/失败判定。
3. **P1**：评分、回放、Python 桥。
4. **P2**：课程/随机化/可视化回放。
