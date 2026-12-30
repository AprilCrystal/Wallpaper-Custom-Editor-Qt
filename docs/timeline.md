# 阶段 15 · 属性动画与时间轴

## 交互和架构参考

| 读过的上游位置 | 许可证 | 在 WPE 中的取舍 |
| --- | --- | --- |
| Kdenlive v24.12.3 [关键帧模型](https://github.com/KDE/kdenlive/blob/v24.12.3/src/assets/keyframes/model/keyframemodel.cpp) 和 [时间标尺](https://github.com/KDE/kdenlive/blob/v24.12.3/src/timeline2/view/qml/Ruler.qml) | GPL-3.0-only 或 KDE 接受的 GPL 版本 | 按帧位置排序、整组撤销、刻度跟随缩放。WPE 不引入 MLT、剪辑片段或 QML |
| Shotcut [TimelineDock](https://github.com/mltframework/shotcut/blob/e9fed3a6e8f32e94b17da0a5e6488203721e0243/src/docks/timelinedock.cpp) | GPL-3.0-or-later | 分离游标位置与视口倍率。以指针为锚点，保留编辑器的组合键 |
| OpenToonz v1.7.1 [FunctionSheet](https://github.com/opentoonz/opentoonz/blob/v1.7.1/toonz/sources/toonzqt/functionsheet.cpp) | BSD-3-Clause | 前后关键帧、按属性分行、拖动和选区。用横轴表示时间 |
| Blender v4.4.0 [关键帧编辑](https://github.com/blender/blender/blob/v4.4.0/source/blender/editors/animation/keyframes_edit.cc) | GPL-2.0-or-later | 移动后重新检查边界、吸附和曲线手柄。保留原生关键帧对象与未知字段 |
| LiveWallpaper [开源动画模块](https://github.com/manndevani/LiveWallpaper/blob/00430400edc711ca412bbbd7925bfc94321e0fad/src/native/anim.c) | MIT | 整帧求值、阶跃方向和回环规则用作待验证假设。分别设计独立的原生小场景取样 |

以上是设计及行为参考。实现采用本仓库的 Qt Widgets、场景文档和原始 JSON 局部写入机制，没有引入上述项目的代码或运行时依赖。

官方资料覆盖[时间轴和曲线](https://docs.wallpaperengine.io/en/scene/timeline/introduction.html)、[播放方式](https://docs.wallpaperengine.io/en/scene/timeline/modes.html)、[组合动画](https://docs.wallpaperengine.io/en/scene/timeline/combined.html)、[事件](https://docs.wallpaperengine.io/en/scene/timeline/animationevents.html)及 [IAnimation](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/IAnimation.html)。本机声明可在用户所选安装的 `ui/dist/monaco/autocomplete/lib.sceneScript.d.ts` 中只读核对。以本机文件和实测确定可编辑范围，不能将文档中的模式名直接当作存档枚举。

## 31 个 Scene 的原始结构

- 14 个场景有属性动画，合计 81 条轨道、123 个分量通道、582 个关键帧。另有 51 个 `animationlayers` 下的数字动画编号，留给骨骼模块，不能当作可展开的属性曲线。
- 字段以 `value` 为基础值，`animation` 与 `script` 可共存。32 条动画有脚本。除图层属性外还发现了效果通道常量和粒子实例覆盖。60 条为标量，21 条为三个分量。原有通道名为 `c0`、`c1`、`c2`。18 条有相对值标志，1 条有额外的 `previewvalue`。
- `options.length` 用帧表示。27 个通道在长度这一帧有有效键，不能一律截到长度减一。72 条为 30 fps，9 条为 15 fps。42 条循环、39 条单次。33 条开启回环，其余的 `wraploop` 为 null。15 条初始暂停。5 条有名字，名字可在不同图层上重复。5 条根轨道与 7 条子轨道使用同层属性键互相引用。样本里仅发现一个空的事件表，无法由此推断事件载荷。
- 582 个出手柄中 506 个启用了 `magic`，42 个禁用，34 个启用但无自动标志。自动手柄有非零偏移，读取时必须保留其实际坐标。入、出手柄各自保存开关、X 比例和 Y 偏移。编辑一个通道不应重算无关曲线。

## 播放器探针

在 640 × 360 的独立工程上让纯色方块沿 X 移动，基础值为 80，关键帧在 0 与 60，数值分别为 80 与 560。由原生 SceneScript 在另一个属性中获取动画，暂停并调用 `setFrame`。每个位置保持两个更新周期，读取 `getFrame()` 和图层实际 X。采样在 0、7.5、15、22.5、30、37.5、45、52.5 和 60 帧，以下为代表值。层级和场景级的具名查找都曾定位此单一动画。

| 试验 | 原生结果 |
| --- | --- |
| 双侧禁用、双侧水平平滑 | 第 15 帧分别约 199.988、130.820。后者的第 45 帧约 509.169 |
| 仅启用出手柄、仅启用入手柄 | 第 30 帧分别约 213.480、426.504 |
| 水平比例为 ±0.5，垂直偏移为 ±40 | 第 15 帧约 178.424，第 45 帧约 461.562 |
| 阶跃标志分别写在起点和终点 | 终点带 `step` 时会保持 80 到第 59 帧。改为 0 至 8 帧，7.5 帧实际为 320，符合按相邻整帧混合的结果 |
| 相对值 | 0、30、60 帧分别为 160、约 400、640。以基础值加偏移 |
| 延后首键或提前末键 | 键在 15、45 帧时，之前持有首值，之后持有末值 |
| 平滑回环 | 末键恰为长度时，值被首键覆盖。改为第 30 帧达到 560、首键出手柄 Y 为 120，15、45、60 帧分别约 365、275、80，末端对应镜像入手柄 |
| 自动手柄保留非零偏移 | 左侧 (0.55, 240)、右侧 (−0.9, 100) 时，第 30 帧约 486.417，第 52.5 帧约 577.069，曲线允许越过终值 |

这组测量用于验证数据和辅助曲线，无法证明其他脚本、变形和原生场景的逐帧一致性。手动定位到某个帧值也不能证明播放器自动循环、反向或暂停的时间行为。动态画面继续由用户选择的 Wallpaper Engine 播放器提供。
