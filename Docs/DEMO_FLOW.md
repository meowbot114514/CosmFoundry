# CosmFoundry 完整体验 Demo 流程

> 目标：在一次会话中覆盖基地/机库、飞行与地图、殖民地视图、区块建筑摆放、深空信号和全星系卫星网络，并能重复执行。

## 1. 自动核心流程

启动：

```powershell
.\Scripts\Build\Build.cmd -Target CosmFoundryEditor -Configuration Development
E:\UE\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe `
  E:\uep\CosmFoundry\CosmFoundry.uproject -game -windowed -ResX=1600 -ResY=900 `
  -CosmDemoBase -CosmStartBody=Foundry-1 -CosmStartAlt=120 -CosmInfiniteFuel
```

进入游戏后执行：

```text
CosmDemoExperience
```

流程自动执行：

1. `CosmSignalRadarDemo`：母星 3 个雷达站 + 3 个殖民地区块；
2. 打开殖民地视图，初始聚焦区块；
3. 在区块内自动放置 `CommandCenter` 和 `Solar`；
4. 关闭殖民地视图，打开系统地图，切换地图内 SAS；
5. 生成 120 颗全星系信号卫星；
6. 统计终端/连通数量；
7. 清理压力卫星，关闭地图。

成功结束日志：

```text
CosmDemoFlow: COMPLETE failures=0
CosmSatNet: spawned=120/120 bodies=5 deep=24 connected=121
CosmDemoFlow: terminals=124 connected=121
```

### 重复验证

每次重复应在**新进程**中执行，避免上一次殖民地库存/建筑占用影响下一次：

1. 关闭游戏；
2. 重新启动；
3. 执行 `CosmDemoExperience`；
4. 检查 `COMPLETE failures=0` 和 `spawned=120/120`。

本项目已连续在新进程中运行两次，两次均为 `failures=0`。

## 2. 扩展手动体验

自动流程之外，建议按以下顺序体验当前完整功能：

### A. 基地与机库

- 出生在赤道基地，机库/发射台/源船已摆放；
- 按 `B` 进入 VAB：
  - 目录拖入部件；
  - 拖动已放置部件并吸附；
  - 对称、旋转、撤销/重做；
  - 检查分级条与释放顺序；
  - `LAUNCH` 发射，`B` 退出。

### B. 飞行与系统地图

- `W/S` 油门，`A/D` 转向，`T` SAS，`Z` rails/manual；
- `M` 系统地图：
  - 轨道/天体/时间徽章；
  - 天体菜单、转移计划；
  - `T` 在地图内开关 SAS；
  - 右键/左键旋转、滚轮缩放；`M` 返回飞行。

### C. 殖民地

```text
CosmSignalRadarDemo
Q
```

- tile overview 点击区块只选中；
- `AIM AT COLONY` 进入区块近景；
- 右侧 `BUILD · DISTRICT` 选择 11 种 stock building；
- 鼠标移动查看 ghost，左键放置，`Esc` 取消；
- `BACK TO TILES` 或 `Q` 返回 tile 视角；
- `PLANETS` 切换不同天体，再切回主星检查建筑是否错位/抖动。

### D. 深空信号

```text
CosmSignalInfo
M
CosmSignalLines
```

- 地图看路由亮绿、可用边暗青、遮挡红色虚线；
- 飞行视图不显示信号线；
- 雷达节点随星球轨道移动。

### E. 全星系卫星压力

```text
CosmSignalSatelliteStress 240
```

- 等待生成完成；
- `M` 查看网络（超过 900 条网络边时自动截断，仅保留路由）；
- `CosmSignalSatelliteClear` 清理并恢复信号刷新。

### F. 回归检查

```powershell
.\Scripts\Test\RunTests.cmd -TestFilter CosmFoundry
.\Scripts\Test\RunTests.cmd -Game -TestFilter CosmFoundry.Baseline
```

当前基线：62 项编辑器测试 + 17 项玩法基线。

## 3. 验收清单

- [ ] `CosmDemoExperience` 日志 `COMPLETE failures=0`
- [ ] 120/120 卫星生成，覆盖 5 个天体
- [ ] 殖民地近景可放置 stock building，库存扣减
- [ ] 点击区块只选中，AIM 才进入近景
- [ ] `BACK TO TILES`/`Q` 能退出近景
- [ ] 飞行视图无信号线，地图有线且遮挡不穿透星球
- [ ] 多次切换星球后主星建筑/相机不再错位抖动
- [ ] 地图内 SAS 立即生效
- [ ] 62/62 编辑器测试、17/17 玩法基线通过