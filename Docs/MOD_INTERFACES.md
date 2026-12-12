# CosmFoundry Mod 接口清单

本地内容目录沿用 `v0.2.0` 的内置部件和配方。内容来源与使用方见 [重构后架构](TARGET_ARCHITECTURE.md#内容与创意工坊预留)。

## 包入口与清单

内置内容、本地 `Mods` 目录和未来的创意工坊安装目录都是内容来源。内容来源提供包根目录及来源信息。游戏在建立或恢复会话时解析清单、依赖和定义，发布该会话使用的内容目录。VAB、世界启动、建造和读档通过同一目录查找定义。

本地包放在项目或成品包游戏目录的 `Mods/<包目录>/manifest.json`。启动时也可以传入 `-CosmModsDir=<目录>`。`-CosmSystemId=<星系ID>` 选择已注册的星系，`CosmLoadModCraft <配方ID>` 在 VAB 加载包配方，`CosmPlaceBuilding <建筑ID>` 开始已有的放置流程。

| 清单字段 | 作用 |
| --- | --- |
| `schema` | 清单结构版本，由对应版本的读取器解析。 |
| `package_id` | 内容包的稳定 ID，例如 `example.flightpack`。同一个包从本地目录移到工坊后沿用该 ID。 |
| `version` | 三段数字发布版本，用于依赖解析和存档恢复。 |
| `dependencies` | 所需包的对象数组，每项声明 `package_id` 与准确的 `version`。空数组表示可独立使用。 |
| `definitions` | 本包提供的定义。每项声明 `kind`、全局定义 `id` 和相对于包根目录的 `file`。 |

以下示例描述当前清单结构。

```json
{
  "schema": 1,
  "package_id": "example.flightpack",
  "version": "1.0.0",
  "dependencies": [],
  "definitions": [
    {
      "kind": "part",
      "id": "example.flightpack:engine_small",
      "file": "parts/engine_small.json"
    }
  ]
}
```

定义 ID 使用 `包ID:内容名`，例如 `example.flightpack:engine_small`。文件路径和显示名可以随包调整，存档引用以定义 ID 为准。依赖先于使用方解析，同一组包和版本得到一致的目录。重复 ID 和缺失依赖的诊断包含包 ID、定义 ID 或文件路径，以及具体原因。

## 内容接口

| 定义类型 | 数据与单位 | 使用方与落点 | 当前可复用入口 |
| --- | --- | --- | --- |
| `part` 零件 | 部件 ID、质量（kg）、连接节点、分类与能力参数。发动机推力用 N，比冲用 s，油箱容量用 kg。 | VAB 列出并装配零件，`CosmVessel` 按已支持的能力运行。读档按同一个 ID 还原零件定义。 | [`CosmPartCatalog` 和 `UPartDefinition`](../Plugins/CosmVessel/Source/CosmVessel/Public/CosmVesselPartCatalog.h) |
| `craft` 飞船配方 | 部件 ID、连接、分级和局部变换。旧配方沿用 `loc_m`（米）和 `rot_deg`（度）。 | VAB 加载与预览，使用统一目录解析部件。 | [配方 schema 1](SAVE_AND_CRAFT_FORMATS.md#1-vab-craft-json已实现) |
| `system` 星系 | 星系与天体 ID、母天体、轨道、半径、大气与地表生成参数。轨道和地表数据注明单位与参考天体。 | 游戏层选择并加载星系，`CosmOrbital` 注册天体，`CosmPlanetary` 读取地表定义。 | [`CosmSystem.json`](../Config/CosmSystem.json) 与 [星系读取器](../Source/CosmFoundry/Private/CosmSystemLoader.cpp) |
| `building` 建筑 | 建筑 ID、占地、坡度（度）、间距（米）、施工时间（s）、成本和每秒产耗。 | 建造界面列出已启用的建筑，`CosmColony` 应用放置、施工与产耗规则。 | [`UBuildingDefinition`](../Plugins/CosmColony/Source/CosmColony/Public/CosmColonyTypes.h) |
| 资产引用 | 稳定的引用 ID，由内容目录交给资产解析。 | 样包复用已有的资产引用。自定义网格和材质随独立的 Cook 与资产发布契约接入。 | `UPartDefinition`、`UBuildingDefinition` 的现有表现字段 |

零件定义通过 `base_part` 复用已有网格、连接与能力，允许覆盖 `display_name`、`dry_mass_kg`、`max_thrust_n`、`isp_s` 和 `fuel_capacity_kg`。`dry_mass_kg` 写入零件的物理配置（`Physics.DryMassKg`），外观（`Visual`：网格、材质、渲染尺寸、枢轴）沿用基础零件；其余物理/外观字段由内容包后续 schema 扩展。内置 ID 接受 `cosmfoundry.base:` 前缀和旧 `PartId`。建筑定义使用 `footprint_m`、`max_slope_deg`、`min_spacing_m`、`build_time_s` 和按资源名称索引的 `build_cost`、`production_per_s`、`consumption_per_s`。星系与配方使用现有的 JSON 结构。

本地发动机样包及配方见 [样包目录](../Tests/Fixtures/Mods/example.flightpack)。

~~~powershell
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Mods.LocalPartLaunch -ModsDir .\Tests\Fixtures\Mods
~~~

## 游戏内部接口与职责

| 接口 | 输入与结果 | 责任归属 |
| --- | --- | --- |
| `UCosmContentCatalog::RegisterPackageDirectories`（内部） | 接收包目录，按依赖顺序注册定义。`GetDiagnostics` 提供目录构建结果。 | 游戏层。未来的 Steam 安装目录复用该入口。 |
| `ListParts` / `ResolvePart` | 列出可用零件，或按稳定 ID 取得定义。兼容读取沿用旧 `PartId`。 | 会话目录，供 VAB、装配和读档消费。 |
| `ResolveSystem` / `ResolveBuilding` | 按 ID 取得星系 JSON 或建筑定义。 | 游戏层选择星系，`CosmOrbital`、`CosmPlanetary` 和 `CosmColony` 接收各自的数据。 |
| `ResolveCraft` | 按 ID 读取配方 JSON，VAB 解析部件引用、连接和分级。 | 会话目录提供内容，VAB 保留配方校验和装配。 |
| `CollectPackagesFor` / `ValidatePackages` | 根据定义 ID 收集所属包及其依赖，读档时校验实际安装版本。 | `UCosmSaveSubsystem` 通过内容目录记录并验证依赖。 |

会话内容目录使用 `CosmVessel` 的内置部件工厂创建原版定义。VAB 和世界读档共用已经注册的零件，建筑放置由同一目录解析定义 ID。相关入口见 [内容目录](../Source/CosmFoundry/Private/CosmContentCatalog.cpp)、[VAB 子系统](../Source/CosmFoundry/Private/CosmVabSubsystem.cpp) 和 [存档子系统](../Source/CosmFoundry/Private/CosmSaveSubsystem.cpp)。

## 配方、存档与版本兼容

- 包 `version` 记录内容发布版，`schema` 记录对应文件的结构。字段语义发生变化时，定义新 schema 的读取或迁移方式。
- 配方 schema 1 和世界存档 schema 1/2 走兼容读取。迁移时保留部件、建筑和天体的定义标识，并将飞船等运行实例的持久 ID 单独保存。
- 新的 Mod 内容存档记录实际使用的包 ID 和版本。在应用世界状态前完成包、天体和部件引用的校验。缺失时提示所需包与定义，保留当前世界和原存档。
- 星球生成缓存依照定义和生成器版本重新生成，相关约定见 [存档与飞船配方格式](SAVE_AND_CRAFT_FORMATS.md#3-生成缓存不是存档)。

## 接口验收

| 接入环节 | 验收场景 | 可观察的结果 |
| --- | --- | --- |
| 统一内容目录 | 从内置来源加载现有星系、部件和建筑。读取一份旧配方。 | 内置目录一致，旧 `PartId` 解析到原部件，装配和分级结果一致。 |
| 本地 Mod 与旧档 | 启用发动机样包，在 VAB 装配并发射，存档并重启游戏。 | 零件使用样包定义的参数。读档后能恢复飞船、燃料、分级和同一零件 ID。 |
| 依赖和恢复诊断 | 测试缺少依赖、重复 ID 和存档引用未安装内容。 | 能定位具体包和定义。存档无法恢复时，当前世界与原存档保持完整。 |
| 成品包 | 在干净 Win64 运行目录离线启用同一个样包，复跑装配、发射和跨重启恢复。 | 打包游戏通过自己的内容入口完成闭环。未来的工坊提供者对同一目录格式复用此验收。 |
