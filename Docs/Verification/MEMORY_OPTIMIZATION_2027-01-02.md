# 内存与提交峰值分析与优化（2027-01-02）

## 现象

两次从 VAB 发射 F/A-18D 时在 `GenericPlatformMemory.cpp:300` OOM：

- 失败分配：116.7 MiB（单次）
- 系统提示：页面文件太小，无法完成操作
- 崩溃时进程：物理约 4.3 GiB，虚拟提交约 5.67 GiB；系统提交上限 47.4 GiB 已耗尽
- 系统页面文件：初始 8 GiB / 上限 16 GiB
- 日志：`Launch-dockmanual-20270102-221110.log`

## 直接原因

- 发射 F/A-18D 时 `RebuildAircraftArticulationVisuals` 同步加载 111 个静态网格并创建 111 个 `UStaticMeshComponent`（约 +0.65 GiB 进程内存）。
- 此时 VAB 的预览批次、高亮覆盖层、拖拽 ghost 组件仍未释放；同时后台应用（Firefox、Docker 等）占用了大部分系统提交。
- 启动平台为 `UnrealEditor.exe -game`，编辑器进程自身基线约 3.2–3.6 GiB，远高于 Win64 打包游戏。

## 已实现

- `UCosmVabSubsystem::FinishLaunch` 在构建并校验发射定义之后、创建新飞船之前：
  - `ClearPreview()` 释放 VAB 预览实例与高亮组件；
  - `DestroyGhostPreview()` 释放拖拽 ghost；
  - `GEngine->TrimMemory()` 执行完整 GC、RHI flush 和已注册的内存回收委托。
- 验证：`F35ALaunch`、`FA18DSystems`、`F35ANoSasControl`、`FA18DNoSasControl` 4 项通过（`GameplayTests-20270102-223449.log`）。

## 后续建议

1. 日常游玩/性能测试优先使用 Win64 打包构建（`Saved/Package/.../CosmFoundry.exe`），避免编辑器约 3 GiB 的常驻开销。
2. 低内存机器提高 Windows 页面文件上限并关闭后台大占用应用。
3. 美术侧可把 F/A-18D 的 111 个 articulation 小网格按刚性分组/通道合并，或改成按需加载，进一步降低发射时的瞬时内存峰值。
