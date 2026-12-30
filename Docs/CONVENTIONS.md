# 项目目录与开发规范

## 1. 目录职责

| 目录 | 允许内容 | 禁止内容 |
|---|---|---|
| `Source/CosmFoundry/` | 游戏模块：GameMode、PlayerController、地图/HUD、VAB、地表、会话 | 通用轨道/行星/飞船底层实现 |
| `Source/CosmFoundry/Private/Tests/` | Unreal Automation 测试 | 运行时逻辑 |
| `Plugins/CosmCore/` | 单位、时间、原点、事件总线、架构追踪 | 行星/飞船/游戏模块依赖 |
| `Plugins/CosmPlanetary/` | 行星数据、地理、地形、全球图、球壳 | 轨道求解、飞船 |
| `Plugins/CosmOrbital/` | 天体注册、SOI、Kepler、patched conics | 渲染、UI、输入 |
| `Plugins/Cosm*/Source/Cosm*/Private/Tests/` | 插件纯函数测试 | 游戏输入/UI 测试 |
| `Config/` | `CosmSystem.json`、引擎/输入/项目配置 | 个人本机配置、绝对路径 |
| `Content/` | 手工 uasset/umap/音频/贴图；星球缓存 README | 自动生成的 `*.cosmplanet` / `*.cosmhydro` |
| `Docs/` | 架构、设计、ADR、构建/测试、归档 | 临时笔记、截图堆 |
| `Scripts/` | 可复用的构建/测试/CI/开发脚本 | 依赖个人桌面路径的脚本 |
| `Tests/` | 测试策略、手工验收清单、测试数据说明 | 编译产物 |

原则：

- 一个模块只做一件事；跨模块通过 `CosmCore` 类型/子系统或事件总线。
- 不把生成物、日志、缓存、IDE 文件提交到 Git。
- 不把绝对路径写入仓库；脚本用 `$PSScriptRoot` 或环境变量。
- 新系统先建目录/接口/文档，再实现。

## 2. C++ 命名

沿用 UE 与现有代码风格：

- `UCLASS`：`UCosmXxx`
- `AActor`：`ACosmXxx`
- `USTRUCT`：`FCosmXxx`
- `UENUM`：`ECosmXxx`
- 接口：`ICosmXxx`
- 私有成员：`PascalCase`（现有风格）或 `b` 前缀布尔。
- 函数：`PascalCase`；访问器 `GetXxx` / `IsXxx`。
- 文件：类名去掉前缀，如 `CosmOrbitSubsystem.h`。
- 单位后缀：`M`、`Mps`、`Mps2`、`Sec`、`Kg`、`N`、`Deg`、`Rad`。
- 坐标系后缀：`UniM`（宇宙米）、`WorldCm`（UE 厘米）、`RelM`（体相对米）。

## 3. 坐标/时间规则

- 任何轨道/天体位置使用双精度 `FVector`（米），不要转 float 后长期保存。
- 物理/渲染使用 UE 世界厘米；跨 origin rebase 的状态必须保存为宇宙/体相对双精度。
- 时间只通过 `UCosmTimeSubsystem` 推进；禁止在自动转移路径写 `SetUniverseTime` 绕过飞行过程。
- 速度转换必须明确参考系：体相对 / 绝对 / 世界。禁止把 `Vessel->GetUniverseVelMps()` 当绝对速度使用。
- 新代码涉及 SOI 切换时，必须考虑父体重根和双曲/逃逸回退。
- PQS 视觉与物理必须共享同一高度函数、同一 LOD 邻居层级和同一 `GridRes`（默认 `CollisionGridRes=0`）；不得用低分辨率碰撞体近似视觉地形而不标注。
- PQS 顶点必须相对块中心存储；禁止把地心绝对坐标直接转 float 作为顶点。

## 4. 文档规则

- 新功能：在 `Docs/` 增加设计说明，并在 `Docs/README.md` 加链接。
- 影响架构的决策：新增 `Docs/adr/NNNN-title.md`，更新 `adr/README.md`。
- 设计文档至少包含：目标、非目标、数据流、边界条件、验证方式、回滚/兼容性。
- 一级模块必须维护 `Docs/Modules/<NN_Name>/` 下的五份文档：`REQUIREMENTS.md`、`DESIGN.md`、`TASKS.md`、`TESTS.md`、`STATUS.md`，并从 `Docs/Modules/README.md` 可达。
- 代码行为变化时，同一提交内更新对应模块的 `STATUS.md` 与 `TESTS.md`。
- 过时文档移到 `Docs/Archive/`，不直接删除。
- 文档中的命令、类名、配置键保持可搜索的英文原文。

## 5. Git 工作流

分支：

| 分支 | 用途 |
|---|---|
| `main` | 可构建、可运行、测试通过的基线 |
| `feature/<topic>` | 新功能 |
| `fix/<topic>` | 缺陷修复 |
| `docs/<topic>` | 文档/规范 |
| `chore/<topic>` | 构建、工具、依赖 |

提交信息（Conventional Commits）：

```text
feat(transfer): add finite-burn capture ellipse
fix(input): suppress look when arch panel is hovered
docs(arch): document module dependency direction
test(orbital): add Kepler round-trip automation test
chore(build): add reproducible build script
```

要求：

- 一个提交只做一件逻辑事；不要混入格式化/重命名和功能修改。
- 提交前至少执行 `Scripts/Test/RunTests.cmd` 或说明未运行原因。
- 不提交 `Binaries/`、`Intermediate/`、`Saved/`、`DerivedDataCache/`、生成的星球缓存。
- 大二进制使用 Git LFS；新增前确认 `.gitattributes` 规则。

## 6. 资产规范

- `Content/CosmPlanetAssets/*.cosmplanet` 与 `*.cosmhydro` 是可再生缓存，默认不提交。
- 需要固定世界种子/画面时，使用 LFS 单独提交并在文档记录生成参数。
- `uasset` / `umap` / 图片 / 音频 / 模型走 LFS。
- 不在 Content 中放临时截图、日志、备份文件。

## 7. 脚本规范

- PowerShell 脚本必须支持 `-?` / 明确参数，不依赖交互输入。
- 默认从脚本位置推导仓库根目录，不硬编码 `E:\uep`。
- 引擎路径优先 `-EngineRoot`，其次 `UE_5_8_ROOT`，最后常见默认路径。
- 脚本失败必须返回非 0 退出码，并写日志到 `Saved/Logs/`。
- CI 脚本只调用仓库内脚本，不复制粘贴构建命令。

## 8. 测试规范

- 每次跑测试前，先打开独立的 Aero Monitor 和 Flight Monitor 性能诊断窗口，确认均可见、处于实时跟随状态且连接到本次测试的 Saved 目录。测试期间保持两个窗口开启。连接失败时先恢复监控再启动测试。
- 使用仓库测试脚本自动检查。手工测试先运行 `./Scripts/Test/StartTestMonitors.ps1`，给 UE 传入 `-CosmStream` 并保持气动记录开启。无飞行世界或无受控飞船时说明数据缺失原因，禁止使用旧回放冒充实时数据。详见[构建与测试](BUILD_AND_TEST.md)。
- 做性能对照时，两组保持相同的实时监控、渲染配置、场景参数和采样时长。
- 纯函数（Kepler、Lambert、时间、轨道根数、公式）优先写 Automation Test。
- 状态机/世界交互优先写无渲染 smoke test 或控制台驱动测试。
- 每个修复至少补一个可自动化的回归点；无法自动化时在 `Tests/ManualChecks.md` 记录手工步骤。
- 测试名称：`CosmFoundry.<Domain>.<Behavior>`。
