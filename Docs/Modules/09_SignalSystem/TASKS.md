# 09 · Signal System — 开发任务

## 1. 里程碑

| ID | 任务 | 状态 | 说明 |
|---|---|---|---|
| SIG-T01 | 纯数据与链路预算 | DONE | `CosmSignalTypes`、`FreeSpacePathLossDb`、噪声、等离子 |
| SIG-T02 | 天体遮挡与大气路径 | DONE | `SegmentSphereInterval`、`AtmosphericPathLengthM` |
| SIG-T03 | 多频段链路求解 | DONE | 天线对遍历、频段/距离/预算判定 |
| SIG-T04 | 中继图与路由 | DONE | Dijkstra、余量/跳数、遮挡诊断 |
| SIG-T05 | 天线部件 | DONE | UHF omni、X dish、S relay、OPT deep-space |
| SIG-T06 | 运行时子系统 | DONE | 飞船/天体/地面站快照、自动 DSN、状态缓存 |
| SIG-T07 | 地球/月球/Foundry 中继测试 | DONE | 3 颗中继星绕球体背面 |
| SIG-T08 | 深空光通信测试 | DONE | 1 AU 闭合、40 AU 失败 |
| SIG-T09 | 天线目录测试 | DONE | 4 种天线频段/中继/距离 |
| SIG-T10 | 三雷达站 demo | DONE | 母星 3 个实体 RadarStation + `RADAR_1..3` 地面终端 |
| SIG-T11 | 信号连线显示 | DONE | 仅地图显示；路由/可用边/遮挡虚线，遮挡段按星球裁剪 |
| SIG-T12 | 地图建筑联动 | DONE | 功能建筑图标环、点击打开对应殖民地视图 |
| SIG-T13 | 链路调度/带宽争用 | TODO | 多用户、队列、优先级 |
| SIG-T14 | 存档 | TODO | 地面站与已知中继状态 |

## 2. 验收

```text
- CosmFoundry.Signal.* 7 项自动化通过
- 地球/月球/Foundry 中继：目标在球体背面，经 3 颗中继星回到地面站
- 1 AU 光通信余量 > 0；距离 ×10 损耗约 +20 dB
- CosmSignalInfo 在运行时列出 5 个自动 DSN 与当前船状态
```