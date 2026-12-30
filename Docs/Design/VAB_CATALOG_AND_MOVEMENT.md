# 机库模型目录、拖动与吸附

## 放置部件

左侧目录每排显示三个部件。卡片上方是部件的 3D 模型，下方是可换行的名称。悬停约 0.25 秒开始旋转，移开后回到静态视角。悬停提示保留质量、燃料、推力、比冲、尺寸和 ID。模型按各自包围盒缩放以便辨认，卡片之间不表示实际尺寸比例。

可以从卡片直接拖到装配区，或先单击卡片再单击装配区。绿色预览表示接入挂点，琥珀色表示自由放置。第一件放在平台上，之后的自由放置沿选中件所在的视平面跟随鼠标。松手前移出装配区可取消拖放。未连接部件可选中后用 **FIT** 尝试对齐最近节点。

## 移动与取消

| 操作 | 效果 |
| --- | --- |
| 拖动已放置的部件 | 按抓取点带动子件。开启 LINK 时同步移动同组对称件 |
| 拖动轴柄 | 只沿指定坐标轴移动，网格步长 10 cm |
| 拖动旋转环 | 调整偏航，启用吸附时按 15° 取整 |
| 按住 Shift | 移动或旋转时，后续鼠标位移按 20% 处理 |
| 按住 Ctrl | 暂时跳过挂点和网格吸附，可与 Shift 合用 |
| SNAP | 持续开启或关闭吸附 |
| Esc 或右键 | 取消当前编辑，恢复拖动前的连接和位置。没有编辑时 Esc 仍打开暂停菜单 |
| UNDO | 回退一次已提交的拖动，包含随动子件 |

## 实现边界

`FCosmVabCatalogView` 在独立预览世界通过 `ComposePartLayers` 取得部件网格和材质。目录共用正交图集，预热完成后不再定时重绘整张图集。悬停只渲染一个部件，刷新率上限 24 Hz。无渲染测试进程跳过模型渲染。没有独立美术资产的部件使用与装配场景相同的组合模型。

目录优先按射线命中面选择挂点，未命中时在 56 个视口像素内查询。拖动已有部件时，按相机距离、视场角与视口宽度换算约 24 像素的捕获半径，世界范围限制在 12 到 120 cm。吸附会排除正在移动的分支，轴柄不接受需要横向修正的节点。径向占位按方向检查，不能替代任意外形的网格碰撞检测。操作不改变已有飞船存档结构。

## 验证

```powershell
.\Scripts\Build\Build.cmd
.\Scripts\Test\RunTests.cmd -TestFilter "CosmFoundry.Vab+CosmFoundry.Part.CatalogConsistency"
.\Scripts\Test\RunTests.cmd -Game -TestFilter "CosmFoundry.Baseline.AssemblyLaunch+CosmFoundry.Baseline.PartMassAndThrust+CosmFoundry.Baseline.LegacyCraft+CosmFoundry.Baseline.Vab"
.\Scripts\Test\RunTests.cmd -RenderedGame -Cvar "DisableAllScreenMessages" -TestFilter CosmFoundry.Rendered.VabEditor
```

在渲染窗口确认名称与模型对应、分类后卡片自动排列、移出悬停区域后旋转停止。拖动一对镜像尾翼并取消，确认尾翼和它们的子件都返回原位置。检查空白放置、对齐、撤销与再次拖动是否符合上表。

回退时一起恢复目录控件、预览场景、机库交互和暂停键分流，无需转换存档。
