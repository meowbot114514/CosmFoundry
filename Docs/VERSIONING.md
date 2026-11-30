# 版本管理与发布

## 1. 版本号

采用 `MAJOR.MINOR.PATCH`：

- **MAJOR**：存档/网络协议/模块边界不兼容。
- **MINOR**：可用的新系统或里程碑。
- **PATCH**：修复、性能、内部重构，不改变使用方式。

每次可运行基线同时记录构建号，例如：

```text
v0.1.0-c481
```

`c481` 是内部构建流水号，仅用于追溯日志/截图/测试报告；语义版本以 `v0.1.0` 为准。

## 2. Git 标签

```powershell
git tag -a v0.1.0-c481 -m "Baseline: runtime architecture debugger + input fix"
git push origin v0.1.0-c481
```

标签规则：

- 只在 `main` 的可构建、测试通过提交上打标签。
- 标签信息写明里程碑、关键修复、已知限制。
- 不移动已推送标签；需要修正时递增版本。

## 3. 分支

```text
main
  ├── feature/transfer-capture-ellipse
  ├── fix/arch-panel-look-conflict
  ├── docs/build-and-test
  └── chore/ci-bootstrap
```

- 功能分支从 `main` 创建，合并前 rebase/merge `main`。
- 不直接在 `main` 上开发大功能。
- 发布前在 `main` 跑 `Scripts/CI/BuildAndTest.ps1`。

## 4. 提交类型

| 类型 | 用途 |
|---|---|
| `feat` | 新功能 |
| `fix` | 缺陷修复 |
| `perf` | 性能 |
| `refactor` | 不改变行为的重构 |
| `test` | 测试 |
| `docs` | 文档 |
| `build` | 构建/依赖 |
| `ci` | 流水线 |
| `chore` | 杂项 |

示例：

```text
feat(transfer): insert capture ellipse before circularization
fix(input): suppress LMB look when cursor is over arch panel
test(orbital): cover hyperbolic state/element round-trip
docs(adr): record runtime architecture debugger decision
```

## 5. CHANGELOG

`CHANGELOG.md` 按“新增 / 修复 / 变更 / 已知问题”维护。每次打标签前：

1. 把 `Unreleased` 移到新版本标题下；
2. 写清用户可见行为，不只写文件名；
3. 列出手工验证或自动化测试结果；
4. 记录未解决的已知问题。

## 6. 构建号与日志

- 构建脚本日志：`Saved/Logs/Build-<Target>-<Config>-<timestamp>.log`
- 测试日志：`Saved/Logs/Tests-<timestamp>.log`
- 架构追踪：`Saved/CosmArchitecture.txt`
- 重要测试截图放到 `Docs/Archive/` 或 issue，不提交到 `Content/`。

## 7. 发布检查清单

- [ ] `Scripts/CI/BuildAndTest.ps1` 通过
- [ ] `README.md` / `Docs/README.md` 已更新
- [ ] `CHANGELOG.md` 已更新
- [ ] 无 `Binaries/`、`Intermediate/`、`Saved/`、生成星球缓存进入暂存区
- [ ] 新资产已走 LFS
- [ ] 版本标签已创建并推送
