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

## 现有工程的编辑与回归

`rig_list` 查找带 puppet 引用的图层和无法解析的模型。打开 `rig_get` 查看资源路径、动作编号、包含脚本和绑定的播放实例与修订签名。`rig_pose` 给出单个动作采样和关节模型坐标，`rig_mesh` 分页读取顶点、权重、UV、三角形及单姿态变形参考。两者均不执行脚本、物理、多个实例混合或 IK。局部位置采用模型单位，旋转界面使用度，文件中保留弧度。

`rig_edit` 一次提交一组步骤，可传读到的 `signature` 作为 `expected`。传 `validateOnly` 检查写入结果。前三个读取详情的工具也可对未提交的 `steps` 求值。

- `vertex` 按零起算的 `index` 改 x、y。`weights` 接收 1 至 4 个不同骨骼及非负权重，写入时归一化。`paint` 在绑定姿态按轨迹距离衰减，正负强度分别增加和减少所选骨骼的影响。同一笔扫过两次只算一次。若四个槽位都占用，添加新骨骼会替换最弱的一项。仅有一项影响时，先增加其他骨骼的影响再减弱它。
- `bind` 改父骨骼坐标系下的绑定位置。默认同步平移动作轨道，`follow=false` 只移动绑定点。`frame` 编辑指定动作、骨骼和帧的位置、Z 轴角度、XY 缩放。`tween` 线性或平滑补间指定区间内部的这五项，保留两端和其他通道。保留原有多圈角度。
- `clip` 改帧率和循环方式。动作以文件中的 ID 寻址。`attach`、`play`、`detach` 管理场景里的播放实例。实例有独立 ID，修改速率或显隐只改包装字段的默认值，运行时仍可能由脚本或用户属性控制。
- 只有二进制发生变化时才复制模型与引用它的 JSON，使用内容摘要命名。原文件仍保留，不改共享者。更改模式名时按字节长度调整受影响的后续分段终点，重新解析候选文件后才提交。未知段、IK、变形通道及未经验证的布局保留在原包中，禁止猜测写回。

`tools/verify_rigs.py` 在 31 个 Scene 上比对 CLI 与 MCP。按原字节核对全部顶点、索引、骨骼、权重和 459 条轨道的首、中、末三帧，共 1,377 个姿态样本。其余帧检查缓冲区尺寸与编辑前后的原始字节。对 45 个图层分别编辑、撤销、重做，保存后比较两端包字节并重开。1,488 份原资源逐字节相同。核对 22 个包装值之外的脚本和绑定、7 个重复引用、不含骨骼的几何体以及过期签名拒绝路径。离线小工程另测补间、权重绘制、变长模式、添加和移除实例、全文件每个位置截断及坏索引。
