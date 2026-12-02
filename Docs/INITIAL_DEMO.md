# 初始 Demo 设计：赤道主基地 → 机库 → 发射 → 基地视角

> 状态：可运行首版  
> 入口：`-CosmDemoBase`  
> 适用：Foundry-1 / 太空世界（PQS 地表）

## 1. 流程

```text
[1/4] Equator Base
  飞船停在赤道主基地旁的停机位，机库/发射台已放置
  按 B 进入机库
        │
        ▼
[2/4] VAB
  自动装载 15 件三级演示火箭（Foundry Launch Vehicle）
  可选 SNAP / gizmo 调整，按 LAUNCH
        │
        ▼
[3/4] Flight
  在发射台生成新的 AVessel（满燃料 / stage 0）
  原飞船保留在基地停机位
  飞行器照常飞行；按 Y（或控制台 CosmReturnToBase）
        │
        ▼
[4/4] Base View
  相机/控制切回基地停放的飞船，看向机库与发射台
  刚发射的飞行器保持宇宙状态，继续 rails/manual 飞行
  DEMO COMPLETE（基地视角）
```

## 2. 基地位置

```text
Body:      Foundry-1
Site:      dynamic sunlit equator (lat 0, nearest land to subsolar longitude)
Hangar:    ACosmVabHangar（复用机库/发射台）
Start pad: 发射台旁 +300 m 停机位（避免与新建火箭重叠）
```

- 初始基地不再写死 `EQUATOR 0,0`。`UCosmVabSubsystem::PlaceSunlitEquatorBase()`
  将恒星方向转到星球 local frame，投影到赤道面得到 subsolar 经度，再从该
  经度向两侧扫描最近的**赤道陆地**点。
- 选点规则：`Height > SeaLevel + 25 m`（不是海洋）、周围 ~500 m 环带高差
  <350 m（机库地基不跨陡坡）；优先低地，再按与 subsolar 经度的距离评分。
  先找 ±75° 日面赤道带内的低地（`< SeaLevel + 1500 m`），找不到才放宽到
  `SeaLevel + 4200 m`。避免“正对太阳但落在 4 km 荒原”的坏点。
- `PlaceSunlitEquatorBase()` 会缓存 custom site；进入 VAB 时 `ComputeSiteTransform()`
  直接复用该 lat/lon，不会又回到 0,0 的海面站点。
- `SetupDemoBase()` 把玩家飞船放到机库正前方的 apron 停机位，并把机库/发射台设为 origin 焦点；这样初始镜头看到机库正面和地形，而不是侧墙。
- VAB 进入时会重建同一站点上的机库；取消 VAB 时 `UpdateDemoFlow` 会补回基地机库。
- **机库按 body-relative 锚定**：`ACosmVabHangar::SetBodyAnchor()` 每 tick 用
  SOI 天体位置 + 相对位姿重算 world 位置。行星 rails 运动时基地不会被留在
  宇宙空间里；LAUNCH 后保留的机库也会在 `ExitVab()` 时重新锚定。
- 实测日志：`sunlit equator base lat=-2.000 lon=178.023 height=1340 m
  (sea 1200, sun zenith 2.8 deg)`；基地在赤道附近、日面低地，海拔仅比海面高
  140 m，旁边仍是海洋/海岸而不是把机库放在水里。

## 3. 状态机

`ACosmPlayerController::DemoStage`

| Stage | 目标 | 推进条件 |
|---:|---|---|
| 0 | Equator Base：按 B 进机库 | `EnterVab()` 成功 |
| 1 | VAB：演示火箭已装载，按 LAUNCH | `FinishLaunch()` 调用 `OnDemoVabLaunched()` |
| 2 | Flight：飞行器照常飞行，按 Y 切换基地视角 | `CosmReturnToBase()` |
| 4 | Complete：基地视角，发射船继续飞行 | — |

HUD 使用固定消息 key `31` 显示 `DEMO n/4`，每 0.9 s 刷新一次。

## 4. 入口 / 按键

```text
-CosmDemoBase                 启动初始 demo
B                            进入/退出 VAB
LMB (VAB)                    选择部件；拖 gizmo 轴/偏航环
SNAP (VAB Inspector)         节点/网格吸附开关
LAUNCH (VAB)                 在发射台新建 AVessel
Y                            把视角切回赤道基地（飞行器继续飞）
CosmReturnToBase             控制台等价命令
CosmDemoOverview              QA：机库正面夜景广角镜头（再按一次返回）
CosmWarpInfo                 QA：打印当前 warp 区间/cap
```

## 5. Y 返回基地视角

`Y` **不是**让飞行器返航，也不会传送/再入飞行器：

1. 若发射船在飞行且速度足够，先 `ForceRailsState()`，让它在无驾驶员
   的情况下继续 rails 飞行；仍停在发射台上的船保持 landed/manual 状态。
2. `DemoBaseVessel`（开局停放的那艘船）重新被 possess，origin focus 和
   控制旋转切回基地。
3. `DemoStage = 4`，HUD 显示 `DEMO COMPLETE`。
4. 原飞行器保留 `AVessel`、轨道状态和名字，继续被世界 tick/rails 推进。

基地锚点 `DemoBaseRelPosM` 仍保存为 body-relative，用于机库/视角参考；
`OnDemoVabLaunched()` 在未初始化时也会用发射船位置补一个有效锚点。

## 6. 基地夜间灯光

`ACosmVabHangar::BuildHangar()` 在机库/发射台/停机坪上布置：

- 4 根 26 m 泛光灯杆（235/325 m × ±45 m），每根 420,000 cd，180 m 半径；
- 发射台高位宽域补光 + 机库正面/apron 低位洗墙灯；
- 左右停机坪各 300,000 cd 泛光灯，覆盖 demo 源飞船；
- 机库内部原有高棚灯/低位补光；
- 机库屋顶红色障碍信标。

`UCosmVabSubsystem::Tick()` 在非 VAB 状态下、且玩家在基地 20 km 内时，
仍每 0.2 s 运行 `UpdateStarLighting()`：夜间把机库灯保持在 1.0 强度，
并把全局 post-process auto-exposure bias 拉高；离开基地后不再覆盖当前
星球的太阳方向。`CosmDemoOverview` 可用来检查机库正面夜景。

## 7. Warp 区间

每个 `UPlanetDefinition` 可独立配置：

```text
MaxSettledGroundWarpRate   地面停稳时的上限（默认 1000x）
MaxAtmosphereWarpRate      大气层/安全缓冲区上限（默认 4x）
MaxSpaceWarpRate           该 SOI 内安全高度以上的上限（默认 1000x）
SafeWarpAltitudeM          安全高度；0 = 大气顶 +10 km / 无大气 50 km
```

策略：

- **地面停稳**：接触面高度误差 <5 m、速度 <2 m/s、油门 0，允许到
  ground cap（1000x）。行星推进时飞船固定在 body frame，不跑物理积分。
- **大气层内**：manual 飞行 1x；高于大气顶但在安全高度内也保持 1x/4x。
- **安全高度以上**：受控船请求高 warp 时自动切 rails；warp 降回 ≤4x
  自动回到 manual。若轨道近地点低于安全高度，warp 限制在 4x 防止
  一帧跳过再入；无约束的撞击轨道按剩余时间收紧 cap。
- **其他天体接近**：即使不在当前 SOI，进入其他天体的安全高度也会立刻
  降 cap，避免高 warp 穿过卫星/行星。
- **深空**：SOI 为恒星时 `MaxSpaceWarpRate` 默认 100,000x。

Foundry-1 当前配置：`warpSafeAltitude=110 km`、ground 1000x、
atmosphere 4x、space 1000x；Ceria 70 km，其余无大气天体 15–30 km。

## 8. 多飞行器运算优化

同世界存在多艘船时：

- 非受控船跳过 `UpdateCameraForAltitude()`、相机抖动、weld-spring 视觉 flex；
- 非受控 manual 船跳过 `ApplySas()`；
- 隐藏的 VAB 源飞船保持 tick（保证 body-relative 状态跟随行星），但走上面的后台路径；
- rails 传播仍按 universe time 解析，保持与受控船一致。

这使 demo 中同时存在源飞船、发射新船、以及后续分离子船时，不重复付出相机/视觉弹簧/SAS 的成本。

## 9. 验收基线（2026-12-02）

```text
CosmDemo: base hangar placed at Equator 0.0000 N 0.0000 E
CosmDemo: Equator Base ready pad=... vessel=Vessel_0
CosmVab: launched new vessel 'Vessel_1' ... (source 'Vessel_0' kept)
CosmDemo: view returned to base 'Vessel_0'; launched craft 'Vessel_1' continues at ...
```

- 构建通过
- Automation 28/28（4 项 warp policy + 4 项地图遮挡）
- 模块文档 8×5 通过
- 地面 warp：`cap=1000 requested=100000 effective=1000`
- 200 km 轨道 warp：`rails=1 cap=1000 effective=1000`
- 地图：轨道线在星球背面被裁剪，不再画到星球圆面上

## 10. 已知限制 / 下一版

1. Demo 起点是“坐在停机位飞船里”，不是步行 EVA；后续接地表角色与基地入口触发。
2. 基地目前复用机库几何，缺少独立基地建筑、旗标和指示牌。
3. Y 之后发射船若仍在低空，会继续手动飞行/再入；完整 deorbit 走廊仍待实现。
4. demo 阶段暂不入存档；读档后从头开始。
5. 基地停机位偏移目前按站点 local 轴计算，后续可加入更细的基地布局。
