# ADR 0002: 生成的星球烘焙缓存默认不入库

- 状态：Accepted
- 日期：2026-12-01
- 决策者：CosmFoundry 开发
- 相关模块：`CosmPlanetary`、`CosmFoundry`

## 背景

`Content/CosmPlanetAssets/` 下的 `*.cosmplanet` / `*.cosmhydro` 是运行时生成的星球/地面烘焙缓存，当前约 685 MB。它们能显著缩短启动时间，但：

- 可以由 `-CosmRebakePlanets` 重新生成；
- 与 seed、星球参数、缓存版本强相关；
- 直接提交会让 Git 仓库迅速膨胀，且合并冲突无法处理。

## 决策

1. `*.cosmplanet` / `*.cosmhydro` 默认加入 `.gitignore`。
2. `Content/CosmPlanetAssets/README.txt` 等说明文件保留。
3. 需要固定画面/复现实验时，使用 Git LFS 单独提交，并在文档记录生成参数与缓存版本。
4. `.gitattributes` 已为这些扩展名配置 LFS 规则，避免误提交时进入普通对象。

## 替代方案

| 方案 | 优点 | 缺点 | 为何不选 |
|---|---|---|---|
| 全部提交普通 Git | 克隆即用 | 仓库 GB 级、不可合并 | 不适合 |
| 全部 Git LFS | 版本可追溯 | 需要 LFS 服务器/配额；生成物仍应可重建 | 默认不必要 |
| 完全不保留 | 仓库最小 | 每次启动重新生成，开发迭代慢 | 本地保留缓存，不入库 |

## 后果

- 新克隆首次启动会生成缓存，耗时较长；`Content/CosmPlanetAssets/README.txt` 说明如何预热。
- CI 缓存目录可单独挂载/缓存，不进入 Git。
- 误提交风险由 `.gitignore` + review 检查。

## 验证

- `git status` 不出现 `*.cosmplanet` / `*.cosmhydro`。
- `-CosmRebakePlanets` 能重建缓存。
