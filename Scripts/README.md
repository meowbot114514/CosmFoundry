# Scripts

所有脚本从自身位置推导仓库根目录，默认不依赖个人桌面路径。

| 脚本 | 用途 |
|---|---|
| `Build\Build.ps1` / `.cmd` | 编译 `CosmFoundryEditor` 或其他 target |
| `Build\Package.ps1` / `.cmd` | BuildCookRun 打包 Win64 |
| `Test\RunTests.ps1` / `.cmd` | 运行 UE Automation 测试 |
| `Test\RunGame.ps1` / `.cmd` | 默认启动游戏主菜单。`-Scenario career` 直接进入进度模式，`-Scenario menu` 打开原有开发场景选择器。两种玩家入口使用游戏声音和有限燃料。 |
| `Test\RunAutoTransferSmoke.ps1` / `.cmd` | 自动转移启动路径无渲染 smoke |
| `CI\Test-ModuleDocs.ps1` | 校验 8 个一级模块各有 5 份文档 |
| `CI\BuildAndTest.ps1` / `.cmd` | 模块文档检查 + 构建 + 测试流水线入口 |

## 环境变量

| 变量 | 说明 |
|---|---|
| `UE_5_8_ROOT` | UE 5.8 根目录；未设置时尝试 `E:\UE\UE_5.8` 等默认路径 |

## 约定

- 失败返回非 0 退出码。
- 构建/测试日志写入 `Saved/Logs/`，测试报告写入 `Saved/TestReports/`。
- 不在脚本中修改源码；`-Clean` 只删除生成目录。
- 不复制 `Intermediate/`/`Binaries/` 到其他目录后继续构建，避免源路径缓存不一致。
