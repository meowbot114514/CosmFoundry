# 贡献指南

## 开始前

1. 安装 UE 5.8、VS 2022、Git、Git LFS。
2. `git lfs install`
3. 阅读 [Docs/CONVENTIONS.md](Docs/CONVENTIONS.md)。
4. 运行一次基线构建与测试：

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd
```

## 分支与提交

```text
feature/<topic>   新功能
fix/<topic>       修复
docs/<topic>      文档
chore/<topic>     构建/工具
```

提交使用 Conventional Commits：

```text
feat(transfer): ...
fix(input): ...
docs(arch): ...
test(orbital): ...
chore(build): ...
```

## 修改要求

- 影响架构：先加/更新 ADR 或设计文档。
- 改坐标/时间/存档格式：必须写验证方式，并考虑旧数据兼容。
- 改自动转移/节点路径：必须确认没有新增 `SetUniverseTime`、`InitializeInUniverse` 或直接状态写入到自动路径。
- 新增大二进制：确认 `.gitattributes` 的 LFS 规则。
- 不提交生成物：`Binaries/`、`Intermediate/`、`Saved/`、`DerivedDataCache/`、`*.cosmplanet`、`*.cosmhydro`。

## 提交前检查

- [ ] `Scripts/CI/BuildAndTest.cmd` 通过，或说明未运行原因
- [ ] 新增/修改的测试已在 `Tests/` 文档登记
- [ ] 用户可见行为变更已写 CHANGELOG
- [ ] 没有把本机绝对路径写入源码/脚本/文档
- [ ] 没有提交临时截图、日志、缓存

## 代码风格

- 遵循 UE 与现有 Cosm 前缀命名。
- 单位写在变量/参数后缀：`M`、`Mps`、`Mps2`、`Sec`、`Kg`、`N`。
- 坐标系写在变量后缀：`UniM`、`WorldCm`、`RelM`。
- 不跨模块直接引用；通过 `CosmCore` 类型/子系统或事件总线。
