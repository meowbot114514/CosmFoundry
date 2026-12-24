# 整流罩套件验证（2026-12-25）

设计说明：[Docs/Design/FAIRING_KIT.md](../Design/FAIRING_KIT.md)

## 构建

```powershell
.\Scripts\Build\Build.ps1
```

- 工作树：`E:\uep\worktrees\fairing-kit-1225\CosmFoundry`（分支 `feat/fairing-kit-1225`，基于 `main` 98078ac）
- 结果：`Result: Succeeded`（`Saved/Logs/Build-CosmFoundryEditor-Development-20261225-031815.log`）
- 新增模块依赖：`CosmVessel.Build.cs` 增加 `MeshDescription`、`StaticMeshDescription`，用于运行时构造整流罩网格。

## 自动化测试

### 专项（nullrhi，EditorContext）

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter Fairing
```

`Saved/Logs/Tests-20261225-031721.log` 5/5 通过：

| 测试 | 结果 |
|---|---|
| `CosmFoundry.Part.FairingJettison` | Success |
| `CosmFoundry.Part.FairingMeshGeneration` | Success |
| `CosmFoundry.Part.FairingPetalCounts` | Success |
| `CosmFoundry.Part.LegacyFairingDefault` | Success |
| `CosmFoundry.Vab.FairingDesigner` | Success |

### 全量编辑器（nullrhi）

```powershell
.\Scripts\Test\RunTests.ps1 -TestFilter CosmFoundry
```

`Saved/Logs/Tests-20261225-031933.log`：**230/230 Success**（退出码 0）。包含 `CosmFoundry.Part.*` 24 项、`CosmFoundry.Vab.*` 7 项及全部其余编辑器测试。

### 游戏世界旧档读档（-game，nullrhi）

```powershell
.\Scripts\Test\RunTests.ps1 -Game -TestFilter CosmFoundry.Baseline.LegacySaveRestore
```

`Saved/Logs/GameplayTests-20261225-031417.log`：`Test Completed. Result={Success} Name={LegacySaveRestore}`。  
说明：测试本身成功；外层脚本因 `-game` 运行未输出 `TEST COMPLETE. EXIT CODE: 0` 标记而返回 1，日志中无失败断言。该用例覆盖既有旧档（不含整流罩）的读档；旧档内嵌旧版整流罩快照的迁移由代码路径与 `LegacyFairingDefault`/`FairingDesigner` 中的迁移断言覆盖，未单独构造含旧整流罩的完整 `.sav` 实测。

## 手工/渲染验收状态

- 本轮环境使用 `-nullrhi`；**未在带 RHI 的编辑器中实机点击/截图**验收弹窗布局、分瓣外观、抛罩飞行观感。
- 建议合并前手工检查：
  1. VAB 放 `2.5 m Fairing Interface Ring` + `2.5 m Fairing Barrel` + `2.5 m Fairing Nose Cone`，单击任意段弹出 `FAIRING DESIGNER`；切换 2/3/4/6 瓣观察分缝与摘要；`DONE`/点遮罩关闭。
  2. 从释放序列选中接口环 → Inspector 的 `FAIRING DESIGN  /  PETALS` 按钮。
  3. 旧 craft 加载后默认 3.4 m 2 瓣罩；改瓣数、加筒段替换默认罩。
  4. 发射后 F9：`2 段 × N 瓣` 碎片向四周弹开，接口环留在箭上；再次 F9 无效果。

## 未完成/合并注意事项

- 身份分支 `design/part-identity-1224` 合入时，把 `cfp-000042…000047` 登记到 `part_identity_registry.json`（角色见 FAIRING_KIT §2），目录 active 计数 82 → 88。
- 渲染/布局的实机检查见上。
- 未改 `UCosmSaveGame::CurrentSchema`（仍 6）与 VAB craft `schema`（仍 1），均为可选字段向后兼容。
