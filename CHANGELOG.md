# Changelog

所有重要变更记录在此。格式参考 Keep a Changelog，版本遵循 `Docs/VERSIONING.md`。

## [Unreleased]

### Added

- 运行时架构调试器：`F10` / `CosmArch*`，操作调用树、调用图、反射结构页。
- `CosmArchTrace` 轻量 span 追踪与 `CosmArchDump` 输出。
- Git 仓库基础设施：`.gitignore`、`.gitattributes`、`.editorconfig`、目录规范。
- 自动化构建/测试脚本：`Scripts/Build`、`Scripts/Test`、`Scripts/CI`。
- Unreal Automation 基础测试：Kepler 椭圆/双曲往返、架构追踪捕获。
- 技术文档体系：架构总览、目录规范、构建测试、版本管理、ADR。

### Fixed

- 架构窗口打开时左键点击与飞行 look 冲突；光标在面板上时抑制 look/放置/地图滚轮。
- 普通 `7` 同时绑定自动转移和旧 `WarpTransfer` 时间跳转；旧入口改为 `Shift+7`，普通 `7` 只执行节点自动转移。
- 架构窗口的 Solid Slate 背景与自适应布局。

### Changed

- 默认控制面板移除旧 `WINDOW` / `EXEC` 传送按钮。
- 技术文档入口迁移到 `Docs/README.md`；旧 README 归档到 `Docs/Archive/`。

### Known issues

- 自动转移端到端有限点火仍需在干净飞船会话中复测。
- `ACosmPlayerController` 仍偏大，待按 Input/Map/Transfer/NodeBurn/Surface/VAB 拆分。
- 尚无完整存档/读档。
- 自动化测试覆盖面仍小，端到端飞行仍需手工验收。

## [0.1.0] - 2026-12-01

首个纳入版本管理的基线：

- UE 5.8 KSP 式轨道/时间/行星/飞船/殖民地框架。
- 自动转移、节点链、VAB、地图、地表/EVA、运行时架构调试器。
- C481 构建基线。
