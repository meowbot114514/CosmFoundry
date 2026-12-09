# 07 · Flight & Control — 当前进度

> 更新：2026-12-05
> 成熟度：Beta  
> 完成度：62%

## 1. 已完成

- 油门/姿态/分级/切断输入。
- Manual 使用当前级推力，并由引擎安装位置和湿质心计算力矩。调试 HUD 显示飞行器局部质心坐标。
- 12 种 SAS 模式（含 Node/Target）。
- 相机模式、地面高度 clamp、鼠标滚轮缩放。
- NavBall、飞行 HUD、虚拟控制面板。
- 3D 系统地图、目标选择、rebase 暂停。
- 地图多船标记/轨道，LMB 点击飞行器标记弹出菜单（切换控制 / 设为目标 / 取消）；目标有红框并可用于 SAS Target。
- 节点/自动转移/固定任务入口。
- 月球任务和转移窗口通过逐步更新抵达点火或出发时刻，遵守后台飞船的倍率限制。
- UI 指针抑制。
- 近地默认 PQS-only 控制路径。
- 共享世界的地表 EVA 随出舱生成角色，接管登船目标后回收角色。地表步行使用当前行星 PQS。[EVA 设计](../../EVA_Design.md)
- 地表 EVA 的移动与跳跃统一由控制器分发。出舱时恢复第一人称隐藏的船体并把初始视角朝向原船。独立地表场景用于火箭和测绘飞机飞行。

## 2. 进行中

- 控制器拆分（FLT-T10）尚未开始。
- Enhanced Input（FLT-T11）仍是 legacy axis/action。
- 控制权仲裁/自动驾驶 API（FLT-T12/T13）未实现。
- 太空 EVA 和舱内角色移动已预留控制交接，待实现各自的运动与舱门规则。

## 3. 验证基线

| 项 | 结果 |
|---|---|
| 构建 | 通过 |
| 本模块自动化 | 0 项 |
| 自动转移 smoke | PASS（出发段） |
| 手工 | 发射/分级/SAS/地图/着陆可用 |

## 3.1 性能回归（2026-12-09）

- Manual 飞行已接入 tick/积分/substeps/SAS 耗时与全局 rails/manual/sleeping/part 计数。
- PERF-004 的 1/10/50 艘 manual 阶梯 3/3 通过；报告含 `manual_count`、`manual_integration_count`。
- 详见 [性能测试计划](../../../Tests/PerformancePlan.md)。

## 4. 已知风险

1. **控制器过大**：输入/相机/地图/转移/地表/HUD 混在 `ACosmPlayerController`。
2. **输入冲突**：legacy 映射 + 虚拟面板 + UI 抑制，组合行为难回归。
3. **相机 PQS 采样**：地面 clamp 依赖高度采样，陡坡/悬崖可能穿山。
4. **地表 EVA 碰撞**：行走使用行星高度采样，飞船外壳与基地障碍物的碰撞交互仍待开发。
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
