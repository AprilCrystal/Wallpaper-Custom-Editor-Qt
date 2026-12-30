# 阶段 16 · 原生粒子系统

## 先看原生结构

- 只读核对 31 个场景。27 个场景有粒子，119 个粒子图层引用了 90 份不同的顶层定义，均可在所属包中找到。按子系统递归共 115 份不同的粒子定义，91 条子引用。按每个实例单独展开有 284 个节点，最深到孙节点。有两个定义各带 33 个子系统。仅按文件名展示或修改会混淆同一文件在不同场景、图层和子系统中的用途。
- 指定安装的 `assets/particles` 下有 6 份示例，`assets/presets` 下另有 113 份定义。加上包内 115 份，共 234 份定义均有发射器、初始化器、操作器、材质引用、最大数量和预热时间。201 份有 8 个控制点，10 份仅有 2–3 个，另 23 份省略。不能据此补写所有缺省字段。
- 另查指定安装的 `assets/scenes/particleelementpreviews/<名称>/particles/`。50 个 JSON 含 48 种同名组件示例，分为 3 个发射器、16 个初始化器、25 个操作器和 4 个渲染器。这是新增元素的参考来源。已有工程优先，示例不参与同名资源缺失时的自动替换，不提取整个示例场景。部分示例需要父系统事件、图层或碰撞几何，单拷参数不能保证效果。
- [官方概览](https://docs.wallpaperengine.io/en/scene/particles/introduction.html)说明实例与粒子系统的区别。对照[发射器](https://docs.wallpaperengine.io/en/scene/particles/component/emitter.html)、[初始化器](https://docs.wallpaperengine.io/en/scene/particles/component/initializer.html)、[操作器](https://docs.wallpaperengine.io/en/scene/particles/component/operator.html)、[控制点](https://docs.wallpaperengine.io/en/scene/particles/component/control_point.html)、[渲染器](https://docs.wallpaperengine.io/en/scene/particles/component/renderer.html)和[子系统](https://docs.wallpaperengine.io/en/scene/particles/component/children.html)。新建控制点编辑按 0 为原点、1–7 可偏移处理。旧工程里 0 号也有非零 flags，不批量改写，不根据单个标志推断鼠标行为。

## 开源实现取舍

| 查看过的源码 | 许可 | WPE 的选择 |
| --- | --- | --- |
| Godot 4.4 [GPUParticles2D](https://github.com/godotengine/godot/blob/4.4-stable/scene/2d/gpu_particles_2d.cpp) 与 [ParticleProcessMaterial](https://github.com/godotengine/godot/blob/4.4-stable/scene/resources/particle_process_material.cpp) | [MIT](https://github.com/godotengine/godot/blob/4.4-stable/LICENSE.txt) | 区分节点实例与共享资源。参照出生、运动、显示、子发射等参数分区，以及最小值和最大值的成对约束。提交时检查一对最终数值，不偷偷修正用户已填的另一端 |
| Blender v4.4.0 [粒子属性面板](https://github.com/blender/blender/blob/v4.4.0/scripts/startup/bl_ui/properties_particle.py) | GPL-2.0-or-later | 参照 PARTICLE_PT_emission、emission_source 和 velocity 的分组和按类型显示。原生存档把寿命放在初始化器，保留该顺序和名称。提供参数名用于对照 |

以上只借鉴数据和交互组织。使用 Qt Widgets 和本仓库的文档事务。渲染继续由用户手动指定的 Wallpaper Engine 完成，不在应用中引入其他引擎的运行时、渲染器或代码。

## 0.15.1 的原生预览保护

阶段 16 校准时，我在一份已导出的临时展开工程中新建粒子定义并修改引用，但漏掉了 `wpe-package.json` 的条目。磁盘上能看见这份文件，重新打开再导出的快照却没有它。播放器日志记录了打开该粒子失败，随后 2.8.52 退出。离线复现确认了快照缺文件，无法据此判定播放器进程退出的唯一原因。没有再把这个坏工程交给播放器。原安装和工坊目录未改动。

从 0.15.1 起，所有启动原生窗口的入口先用场景实际索引核对顶层粒子、递归子系统、材质通道和纹理。优先使用工程内文件，其次检查所选播放器的资产目录。未收录的邻近文件不能补上缺口。遇到无法读取、空文件、循环、越界、损坏的 JSON 或缺引用，会在启动前报告失败层和路径。编辑器中通过「检查资源」查看，CLI 与 MCP 使用 `asset_check`，结果中的 `particleCheck` 记录第一个阻断原因。纹理这里只验证有效路径和非空文件，不代替 TEX 解码，不保证任意原生脚本、着色器或参数一定能正常运行。

`tools/verify_particle_guard.py` 在临时目录重建清单缺失、列入、移除三种状态，比较 CLI 和 MCP 结果。31 个原场景均通过，累计 119 个图层、115 份系统、115 份材质、108 个纹理引用，按场景去重。另用独立 Qt 测试验证缺失定义、循环、损坏数据及预览入口拦截。未将坏样本传给真实播放器。

发行目录为 `dist/wpe-tools-0.15.1-Windows-AMD64`。Windows x64 Release 的 8 组 CTest 全部通过。干净 PATH 下验证了 5 个 EXE、32 个 DLL、116 个工具、23 项 Qt 窗口测试和三种主题启动。两套接口重新检查了 31 个 Scene、81 条轨道、582 个关键帧，逐项比对保留的 2,800 个素材。686 张 TEX 和 25 张视频末帧与对照解码一致，15 个 Video 工程通过导入复测。

同一个原生播放器恢复后，首次时间轴请求未取得命名窗口。还原后检查原生界面时只有壁纸库，没有安全启动弹窗。恢复最小化，未点击或修改设置。纯色测试的中点 RGB 为 (255, 0, 0)。随后一次单次动画被截去开头，采样时已移动 191 像素。验证器为单次播放增加 40 帧起点停留，保留运动段、帧率、位置判据和定位用例。重测单次、循环、往返播放和 34 次原生定位通过，最大位置误差 0.313 像素。10 次新开窗口耗时中位数 858.5 毫秒，24 次复用中位数 383.5 毫秒。只报告这轮观测，不作为版本间的性能比较。

另用三份测试工程，先查清单、回读导出包中的 JSON，再让播放器加载。原生粒子红色中心分别为 (416, 138) 与 (224, 138)，符合控制点偏移 (96, 42) 及实例覆盖 (−96, 42)。第三份启用水平速度、短寿命和限时发射，末段没有残留。初次提取只按红通道取阈值，窗口灰色圆角也被算进去。改用红色超出绿蓝的量测量后才报告坐标。这组实验验证预览检查放行的有效包，阶段 16 仍需单独验证产品编辑路径。
