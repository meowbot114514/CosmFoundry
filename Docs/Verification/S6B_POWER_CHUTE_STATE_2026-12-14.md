# S6b 电源件与开伞状态 · 2026-12-14

本文件记录 S6 的第二部分：W3 的 2 件电源进入目录，回收链补上“开伞状态可存档”和“手动开伞键”。S6a 记录见 [回收链](S6A_RECOVERY_2026-12-14.md)。

## 1. W3 电源 2 件

目录 77 → **79 件**（ROSTER 目标数量达成）：

| ID | 名称 | 干重 | 参数 |
|---|---|---|---|
| `battery_l` | Z-2000 Battery | 40 kg | 2 000 EC |
| `solar_l` | OX-4 Solar Array | 120 kg | 6 EC/s |

电总线本来就有容量/发电/初始填充逻辑（`FCosmElectricalBus::Configure` / `Advance`），新件无需改消费方；`CosmFoundry.Part.W3Power` 验证目录值并实际构造总线（2000 + 探针 100 EC = 2100 EC 容量、半满 1050 EC、日照 10 s 后回充）。

## 2. 开伞状态

- `FCosmVesselSystemsState` 新增 `bParachutesDeployed`，`CaptureSystemsState` 记录、`RestoreSystemsState` 恢复；恢复时要求当前船仍有伞面积，避免抛伞后“凭空开伞”。
- 存档字段是可缺省布尔：旧档读入为 false，不需要升 schema。
- `CosmFoundry.Vessel.RecoveryCache` 增加往返断言：部署 → 捕获系统状态 → 新船恢复 → 仍处于开伞状态。

## 3. 手动开伞

- 新增输入动作 `DeployChutes`，绑定 **F6**（P 仍是调试节点绑定），路由到 `ACosmPlayerController::OnDeployChutes()`，对受控/地图船调用 `DeployParachutes()`。
- HUD 按键提示追加 `[F6] chutes`；自动开伞条件保持不变（低空、下降、动压安全）。

## 4. 验证证据

构建：`CosmFoundryEditor Win64 Development`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261214-131625.log`）。

| 检查 | 结果 | 日志 |
|---|---|---|
| `Part.W3Power` + `Vessel.RecoveryCache` + `RecoveryMath` + `Part.W2Recovery` | 4/4 | `Saved/Logs/Tests-20261214-131635.log` |
| 编辑器全量 `CosmFoundry` | 138/138 | `Saved/Logs/Tests-20261214-131704.log` |
| Baseline + Flight（`-Game`） | 50/50 | `Saved/Logs/GameplayTests-20261214-131735.log` |
| 星历/太阳复测 | 4/4 | `Saved/Logs/GameplayTests-20261214-132224.log` |
| 地表保存 / 恢复 | 1/1、1/1 | `GameplayTests-20261214-132242.log`、`-132300.log` |
| 渲染复测 4 场景 | 4/4 | `Saved/Logs/RenderedGameplayTests-20261214-132318.log` |
| Mod 保存 / 恢复 / 缺包拒绝 | 1/1 ×3 | `Saved/Logs/GameplayTests-20261214-132401.log`、`-132420.log`、`-132440.log` |

总线夹具数值：

```text
Bus: 2100 EC capacity, 1050 EC charge, +6.0 EC/s
```

## 5. 边界与下一步

- ROSTER §4.3 的存量件调参（现有伞 50→120/1 200/1 800、鼻锥直径、着陆舱抗撞、尾翼类别、油箱成本）仍未做：这些会移动再入/着陆基线，需要一次专门的基线重录。
- 开伞仍是开/关两态，没有引导伞→主伞分段与开伞过载；部署状态已存档，但伞衣动画/半开未建模。
- 着陆腿仍无动画/压缩行程/多点接触；隔热无烧蚀质量损失。
- 手动开伞键（F6）只做了绑定与控制器转发，未加自动化按键测试；下一次输入层回归时补一条。
- 79 项目录已达成，PART-T18（schema v2 / DataAsset）与 W1 四台参考箭实飞仍是后续收尾项。