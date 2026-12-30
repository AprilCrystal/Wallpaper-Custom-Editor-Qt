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
