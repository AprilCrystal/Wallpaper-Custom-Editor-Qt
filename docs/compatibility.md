# 0.11.1 静态兼容性

## 设计依据

- [Godot 4.4 stable](https://github.com/godotengine/godot/tree/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41) 的 [资源装载](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/core/io/resource_loader.cpp)、[路径](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/2d/path_2d.cpp) 和 [相机](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/2d/camera_2d.cpp)，[MIT](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/LICENSE.txt)。参考其分离逻辑引用、读取位置和视口变换的做法。WPE 坚持先查工程，再查明确选定的库。绑定投影单独计算，不能把静态相机、路径或脚本结果写回坐标。
- [Krita 5.2.9 混合模式注册表](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/pigment/KoCompositeOpRegistry.cpp) 该文件为 LGPL-2.1-or-later。借鉴把操作、名称和分类分开的做法。按本机引擎声明的编号选择 Qt 静态合成操作，动态仍交给 Wallpaper Engine。未复制参考代码或带入新依赖。
- 对照 Wallpaper Engine 的[相机模型](https://docs.wallpaperengine.io/en/scene/models/camera.html)和 [ICamera](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/ICamera.html)。多个可见相机的选择与二维缩放需要独立验证，不能以有路径引用推断正在运动。

## 问题定位

31 个工程中 11 个相机引用的路径文件存在，实际路径数组均为空。285 个位置脚本中有 247 个共享同一份按画布比例定位的脚本。S24 的脚本控制父组和子层会令保存坐标偏离播放位置。验证时分别检查保存值、用户属性默认值、父级矩阵和播放器实测位置。未知脚本不静态执行。

18 条编辑源依赖指向 PNG 或 TEX 编译描述，同名 TEX 已随场景打包。须保留原引用，另行报告编译产物。只按源文件统计缺失会误导用户。原始依赖清单与实际纹理解码错误分开核查。
