# 轨道地图操作 01～06

按 M 进入地图。沿用现有 HUD、轨道颜色、时间角标和 F2 VIS 浮窗。普通点击只打开菜单。按 Esc 或点击菜单外的地图可关闭菜单。

## 相机与选择

| 输入 | 作用 |
| --- | --- |
| 右键拖动 | 旋转。保留原有左右键切换设置，移动达到 5 px 后按拖动处理 |
| 中键拖动 | 在相机平面平移，跟随对象保持不变 |
| 滚轮、Shift + 滚轮 | 平滑缩放、精细缩放 |
| 双击普通飞船标记或天体 | 平滑聚焦。后台卫星保留首次跟踪、再次点选提升为活动飞船的流程 |
| Tab、Backspace、R | 循环焦点、返回上一视角、重置构图并清除平移。地图内 Ctrl + Backspace 打开开发控制台 |
| 悬停轨道 | 查看所属对象、预计经过时间、相对中心天体的高度。多候选时 Alt + 滚轮循环 |
| 左击轨道 | 当前船和预测椭圆轨道可添加或移动节点。其他活动飞船的轨道可聚焦或设为目标 |

## 调整机动计划

1. 在当前轨道选择 ADD NODE。在已有阶段的基础轨道上选择 MOVE NODE，可同步平移后续阶段的时间。在最后一段预测轨道上选择 ADD NODE 可追加阶段。
2. 拖动节点中心调整时间。拖动方向手柄或把鼠标放在手柄上滚动滚轮调整速度增量。Shift 用于微调，双击方向手柄归零对应分量。
3. 右击中心打开节点菜单，选 MANEUVER PLANNER 进入原有 VIS 窗口。Delete 删除所选阶段。Esc 取消拖动，Ctrl + Z 撤销本次开图内的地图编辑，最多保留 32 步。其他系统改写计划后，旧的撤销记录失效。
4. 滚轮优先由鼠标下的浮窗或节点手柄处理。开始拖动后，节点独占这次拖动。

## 事件和时间加速

- 在 Ap、Pe 上可直接选择经过时刻。设置同一中心天体下的目标后，有明确交线时可悬停 AN、DN 查看相对倾角并定位节点。
- CA、TCA 使用飞船侧标记。SOI 进入时间由遭遇前的距离过界求得，与最近接近时间分开。SOI 加速目标设在预计切换前 5 秒，标有 IMPACT 的遭遇则提前 60 秒结束加速，这不是避撞保证。通过 CENTER VIEW 将事件位置移至画面中心。
- WARP HERE 只用于当前受控船的实际轨道。需要处于轨道推演状态、具备控制权限，且无自动任务接管、无更早的待执行节点。保留现有安全倍率限制。预测轨道只用于规划。关闭地图、退出轨道推演或切换中心天体时结束事件加速。
- 普通轨道点拾取覆盖闭合椭圆。双曲线使用已有逃逸与遭遇事件标记。后台卫星群继续使用专用选择流程。

## 实现与验证

[相机与轨道拾取](../../Source/CosmFoundry/Private/Cosm3DMapPawn.cpp) · [输入和菜单](../../Source/CosmFoundry/Private/CosmMapInteraction.cpp) · [飞行控制与拖动](../../Source/CosmFoundry/Private/CosmPlayerController.cpp) · [回归用例](../../Source/CosmFoundry/Private/Tests/CosmMapViewTests.cpp)

重点场景为 CosmFoundry.Rendered.MapOrbitControls、CosmFoundry.Rendered.MapVesselMenu、CosmFoundry.Flight.ManeuverNodeTimeDrag、CosmFoundry.Flight.MapFocusAndPresentation 和 CosmFoundry.Baseline.SwarmMapRoundTrip。
