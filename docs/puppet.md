# 阶段 17 · 骨骼动画与变形网格

## 交互和技术取舍

先查阅 [Wallpaper Engine 的 Puppet Warp 指南](https://docs.wallpaperengine.io/en/scene/puppet-warp/introduction.html)，区分网格、骨骼、动画以及场景里的播放实例。文档面向作者，以下二进制观察来自本地包，不能视为官方的格式保证。

- Godot 4.4-stable（MIT）的 [Skeleton2D](https://github.com/godotengine/godot/blob/4.4-stable/scene/2d/skeleton_2d.cpp#L383-L407) 和 [Polygon2D](https://github.com/godotengine/godot/blob/4.4-stable/scene/2d/polygon_2d.cpp#L315-L375) 将层级变换、绑定姿态和每点四组影响拆开。[多边形编辑器](https://github.com/godotengine/godot/blob/4.4-stable/editor/plugins/polygon_2d_editor_plugin.cpp#L725) 把笔划收成一次撤销。WPE 保留模型坐标和原有四槽顺序，交互时区分选点、权重和局部姿态。
- Blender v4.3.0（GPL-2.0-or-later）的 [armature_deform.cc](https://github.com/blender/blender/blob/v4.3.0/source/blender/blenkernel/intern/armature_deform.cc) 提示要分别检查局部变换与累计权重。Qt 中只做可标识的静态编辑参考，动态效果仍交给原生播放器。
- [WallpaperMachine 的 WPMdlParser.cpp](https://github.com/MMFoundation/WallpaperMachine/blob/6ff40a38b3eaede7fe9658041c0f2fc32d3a041d/Renderer/Engine/src/Scene/Parse/WPMdlParser.cpp#L290-L545) 及 [WPPuppet.cpp](https://github.com/MMFoundation/WallpaperMachine/blob/6ff40a38b3eaede7fe9658041c0f2fc32d3a041d/Renderer/Engine/src/Scene/Parse/WPPuppet.cpp)（GPLv3，6ff40a3）与 [LiveWallpaper 的 figure.c](https://github.com/manndevani/LiveWallpaper/blob/00430400edc711ca412bbbd7925bfc94321e0fad/src/native/figure.c#L514-L574)（MIT，0043040）用于交叉检查模型段、矩阵、轨道顺序和读取边界。实际支持范围由样本字节和独立测试确定。没有引入上述项目的源码、二进制、资产或依赖，项目沿用 MIT-NoClaude。

## 31 包结构调查

对每个包从对象的 image 跟到包内模型 JSON，再沿 puppet 字段核对 MDL，并检查内部材质路径。10 个场景共 45 个图层，38 份模型，其中 19 版 11 份、21 版 3 份、23 版 24 份。共享引用存在于同一场景，修改时须隔离。

| 项目 | 样本实测 | 完整性检查 |
| --- | --- | --- |
| 顶点与索引 | 20,695 个顶点、36,409 个三角形 | 16 位索引，检查段长度和顶点上界 |
| 蒙皮 | 37 份骨架，263 根骨骼，20,401 个带权重点 | 80 字节步长、每点 4 个索引及权重。权重和误差最高约 0.00001004，未编辑时保留原始浮点 |
| 纯网格 | 1 份，294 个顶点 | 48 字节步长，没有骨骼和动画 |
| 动作 | 35 个动画段、51 个动作、459 条逐骨轨道、130,144 个姿态样本 | 每一轨包含末帧，每样本有 9 个浮点。检查动作编号和轨道顺序 |
| 播放实例 | 51 条，13 条可见性、9 条速率带包装字段 | 实例编号与动作编号分开处理。S19 有多个引用不挂播放实例，不能据此判断骨架缺失 |

模型主体有以零结尾的格式标记，材质和网格在前，后续分段给出文件中的绝对终点。两个模型还带裁剪遮罩。绑定矩阵相对于父骨骼，不能把子骨骼的平移直接当画布位置。样本里的骨骼名字均为空，界面和工具须提供稳定的序号。原始字节保留附件、事件、遮罩、模拟参数及无需修改的未知数据。对未验证的布局不进行猜测性改写。

验收分开记录原包读取、编辑后的字节差异、撤销与重开、实际播放的静态和运动姿态。只有静态网格变化不足以证明播放器采纳了编辑。
