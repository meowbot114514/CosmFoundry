# 09 · Signal System — 技术设计

## 1. 模块边界

```text
CosmSignal (Plugin)
  ├── CosmSignalTypes.h     纯数据：终端、天体、链路、路由
  ├── CosmSignal.h/.cpp     链路预算、遮挡、路由、几何纯函数
  ├── CosmSignalSubsystem   运行时快照：天体 + 飞船 + 地面站
  └── Tests/                合成天体与轨道中继测试

依赖：CosmCore、CosmOrbital、CosmVessel
被依赖：CosmFoundry (Game) 的 CosmSignalInfo
```

`CosmVessel` 不依赖信号模块；天线参数作为 `UPartDefinition::Antenna` 数据存在。

## 2. 链路预算

```text
FSPL(dB) = 20 log10(4π d f / c)
EIRP(dBW) = 10 log10(P_tx) + G_tx
P_rx(dBW) = EIRP - FSPL - L_atm - L_plasma + G_rx
N(dBW)    = 10 log10(k T B) + NF
SNR(dB)   = P_rx - N
margin    = SNR - required_SNR
rate      = B * log2(1 + 10^(SNR/10))
latency   = d / c
```

- `d` 为宇宙米；`T=290 K`；`k=1.380649e-23`。
- 等离子项 `0.02 dB/AU`，用于让深空距离有一个独立、可解释的附加项。
- 大气：射线穿过 `R..R+AtmosphereTop` 壳层的长度，X 及以下 `0.002 dB/km`，光通信 `0.2 dB/km`。
- 速率使用收发双方较小的带宽；上限 1 Gbps。
- 频段必须相同，或任一方为 `ANY`。

## 3. 遮挡

对每个不透明天体，计算线段与球的参数区间 `[t0,t1]`。若 `t1 > 1e-5` 且 `t0 < 1-1e-5`，判定遮挡。

- 地面站位于球面时，向外发射的线段 `t1≈0`，不会自遮挡；向球体另一侧发射会 `t1>0`，正确遮挡。
- 大气壳层只累计路径长度，不作为遮挡体。
- 不透明天体包含恒星；行星际链路穿过恒星即断。

## 4. 中继图

- 节点：地面站、飞船、卫星。
- 有向边：`EvaluateLink(i,j)` 有效（SNR 余量 ≥ 0 且未遮挡）。
- 中间节点必须 `CanRelay()`；源/目的例外。
- Dijkstra 代价 `1 + 0.05/(1+margin)`：优先少跳，余量高者略优。
- `FindRoute` 指定目的；`FindRouteToGround` 目标是任一 `bGroundStation`。
- 返回路径、最小余量、总时延、最小数据率、遮挡体。

## 5. 天线数据

`FCosmAntennaSpec`：频段、频率、Tx 功率、Tx/Rx 增益、噪声系数、带宽、最低 SNR、可中继、最大距离。

| 部件 | 频段 | 用途 |
|---|---|---|
| `antenna` / `antenna_omni` | UHF | 近地/地面短距 |
| `antenna_dish` | X | 行星轨道直接链路 |
| `antenna_relay` | S | 多跳中继卫星 |
| `antenna_optical` | OPT | 1 AU 级深空光通信 |

运行时终端可以带多副天线，`EvaluateLink` 遍历组合选最佳。

## 6. 运行时子系统

`UCosmSignalSubsystem` 每秒：

1. 从天体子系统读取半径、位置、大气顶；
2. 自动为每个有地表天体建立 `DSN_<Body>` 地面站（无手注册时）；
3. 遍历 `AVessel`，收集 `Stage >= CurrentStage` 且 `HasAntenna()` 的部件；
4. 对每艘船调用 `FindRouteToGround`；
5. 缓存 `FCosmSignalStatus`，提供 `CosmSignalInfo` 输出。

自动 DSN 是 demo/单人 play 的兜底；正式基地可用 `RegisterGroundStation` 覆盖。

## 7. 失败模式

| 现象 | 判定 | 诊断 |
|---|---|---|
| 星球背面 | 遮挡区间有效 | `BlockedBy` |
| 距离太远 | 余量 < 0 或超过 MaxRange | margin / range |
| 频段不匹配 | 无兼容天线对 | 无链路 |
| 没有天线 | 终端无有效天线 | `NO ANTENNA` |
| 中间节点不中继 | 路由跳过 | 无路由 |

## 8. 测试

- `PathLoss`：闭合公式、10× 距离 +20 dB、噪声/等离子。
- `Occlusion`：地球背面遮挡、头顶可见、大气损耗。
- `EarthOrbitRelay`、`MoonOrbitRelay`、`FoundryOrbitRelay`：3 颗中继星，球体背面目标经 4 跳回到地面站。
- `DeepSpaceLink`：1 AU / 10 AU / 40 AU 光通信边界。
- `AntennaCatalog`：4 种天线部件的频段/中继/距离。

## 9. 后续

- 天线指向与姿态误差、太阳噪声、雨衰。
- 链路带宽调度、多用户争用。
- 地面站网络与殖民地电力消耗。
- 存档记录已发现的地面站/中继状态。