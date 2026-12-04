# 07 · Flight & Control — 当前进度

> 更新：2026-12-01  
> 成熟度：Beta  
> 完成度：62%

## 1. 已完成

- 油门/姿态/分级/切断输入。
- 12 种 SAS 模式（含 Node/Target）。
- 相机模式、地面高度 clamp、鼠标滚轮缩放。
- NavBall、飞行 HUD、虚拟控制面板。
- 3D 系统地图、目标选择、rebase 暂停。
- 地图多船标记/轨道，LMB 点击飞行器标记弹出菜单（切换控制 / 设为目标 / 取消）；目标有红框并可用于 SAS Target。
- 节点/自动转移/固定任务入口。
- 月球任务和转移窗口通过逐步更新抵达点火或出发时刻，遵守后台飞船的倍率限制。
- UI 指针抑制。
- 近地默认 PQS-only 控制路径。

## 2. 进行中

- 控制器拆分（FLT-T10）尚未开始。
- Enhanced Input（FLT-T11）仍是 legacy axis/action。
- 控制权仲裁/自动驾驶 API（FLT-T12/T13）未实现。
- EVA 仍依赖 local tile（FLT-T16）。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | 0 项 |
| 自动转移 smoke | PASS（出发段） |
| 手工 | 发射/分级/SAS/地图/着陆可用 |

## 4. 已知风险

1. **控制器过大**：输入/相机/地图/转移/地表/HUD 混在 `ACosmPlayerController`。
2. **输入冲突**：legacy 映射 + 虚拟面板 + UI 抑制，组合行为难回归。
3. **相机 PQS 采样**：地面 clamp 依赖高度采样，陡坡/悬崖可能穿山。
4. **EVA tile 桥**：按 E 会 spawn local tile，与 PQS-only 目标不一致。
5. **控制权**：自动转移/玩家/远程控制没有统一优先级。

## 5. 下一里程碑

**M7：输入/相机可回归**

1. 抽出 `UCosmInputRouter` / `UCosmCameraController`，行为不变。
2. 增加 SAS/输入抑制/相机 clamp 自动化或最小 world 测试。
3. 定义 `EControlOwner` 并接入自动转移。
4. PQS-only 着陆/低空巡航手工回归。

验收：

```text
- 拆分后输入行为与拆分前一致
- 面板/地图输入不穿透
- 自动转移期间玩家输入不会破坏节点执行
```

## 6. 相关文档

- [需求](REQUIREMENTS.md)
- [技术设计](DESIGN.md)
- [开发任务](TASKS.md)
- [测试用例](TESTS.md)
- [模块索引](../README.md)
- [运行时架构调试器](../../RuntimeArchitectureDebugger.md)
