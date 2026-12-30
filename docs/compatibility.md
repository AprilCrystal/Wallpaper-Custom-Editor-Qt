# 0.11.1 静态兼容性

## 设计依据

- [Godot 4.4 stable](https://github.com/godotengine/godot/tree/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41) 的 [资源装载](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/core/io/resource_loader.cpp)、[路径](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/2d/path_2d.cpp) 和 [相机](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/2d/camera_2d.cpp)，[MIT](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/LICENSE.txt)。参考其分离逻辑引用、读取位置和视口变换的做法。WPE 坚持先查工程，再查明确选定的库。绑定投影单独计算，不能把静态相机、路径或脚本结果写回坐标。
- [Krita 5.2.9 混合模式注册表](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/pigment/KoCompositeOpRegistry.cpp) 该文件为 LGPL-2.1-or-later。借鉴把操作、名称和分类分开的做法。按本机引擎声明的编号选择 Qt 静态合成操作，动态仍交给 Wallpaper Engine。未复制参考代码或带入新依赖。
- 对照 Wallpaper Engine 的[相机模型](https://docs.wallpaperengine.io/en/scene/models/camera.html)和 [ICamera](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/ICamera.html)。多个可见相机的选择与二维缩放需要独立验证，不能以有路径引用推断正在运动。

## 问题定位

31 个工程中 11 个相机引用的路径文件存在，实际路径数组均为空。285 个位置脚本中有 247 个共享同一份按画布比例定位的脚本。S24 的脚本控制父组和子层会令保存坐标偏离播放位置。验证时分别检查保存值、用户属性默认值、父级矩阵和播放器实测位置。未知脚本不静态执行。

18 条编辑源依赖指向 PNG 或 TEX 编译描述，同名 TEX 已随场景打包。须保留原引用，另行报告编译产物。只按源文件统计缺失会误导用户。原始依赖清单与实际纹理解码错误分开核查。

## 实现和对照

- `asset_list` 的 `source` 和 `counts` 保持来源统计。`resolution` 和 `resolutionCounts` 区分已有编译 TEX、资产库未指定、未定位、被拦截及运行时引用，`parseErrors` 独立计数。检查 31 包，包内 4753、指定引擎 1492、运行时 53、编译源 18、解析错误 0。按路径识别的 34 个音频条之外，S05、S06 和 S14 各有一个仅以中文参数辨识的音频条。
- 模型、材质、TEX、字体均优先用包内资源。专测引擎同名 TEX、包内覆盖、撤销和损坏资源。0.11.1 时静态画布和拖动代理共用 13 个 Qt 混合模式映射。[0.20.1](blending.md) 已经扩展到 33 个图层编号，未识别的值仍列入静态近似。缓存已栅格化文本，上限 32 MiB，字体文件内容或样式变化时重绘。
- 识别到 247 个与已核对脚本完全一致的位置声明。使用项目默认属性解析了 246 个。S19 的 5236 绑定了项目中不存在的 x9、y9，保留原始坐标并单独提示。另 38 个脚本位置交给运行时。S24 投影显示 19 个比例定位、4 个运行时定位、70 项默认属性赋值。原先超出画布的四个可见文本对象回到画布内。时钟 267 的投影锚点约为 (3509.57, 1551.52)，原始锚点为 (4138.54, 1206.20)。
- 实测父组缩放、子层负比例坐标、无相机、默认相机、1.5 倍缩放、相机 X 偏移和通过编辑器创建的带 XY 偏移相机。5 次独立串行播放，每次两个红绿色块，比较包围盒中心和尺寸。无相机和默认相机误差为 0，其余不超过 1 像素。相同标记不代表整张壁纸逐像素一致。仅验证未旋转、无父级的二维默认相机，空路径可诊断，运动路径尚未提供关键帧编辑。
- `WPE_TEST_UNATTENDED=1` 供无交互原生验证使用，专用命名窗口位于虚拟桌面右侧。验证器只在确认本地定位脚本摘要后使用脚本，未上传脚本、画面或资产。

## 发行记录

Windows x64 Release 0.11.1 已打包。6 组 CTest 通过。解压目录使用系统 PATH 检查 81 个工具、两种布局、三种主题设置、编辑、导出和重新打开，发行测试 11 项通过。额外实窗用例 `projectedCamera` 的工作室深色和经典浅色截图已获用户确认。ZIP SHA-256 为 `69BEED150FBE0F7BAFEF1E158254EA0542AB2047CE5859C851165A36518E659B`。

## 复查

```powershell
python -B tools/verify_projection.py --exe $exe --source $samples --assets $assets --report $offline
python -B tools/verify_projection.py --exe $exe --source $samples --assets $assets --player $player --report $native
```

第二条需指定已运行的播放器，且不与其他原生预览并行。

## 0.20.3 复测

S12、S13 中各有两个位置脚本与已审查源码仅相差最后的换行。为其中无末尾换行的版本补充独立摘要，仅接受两份完整文本，未放宽其他语句的检查。CLI 与 MCP 分别复测 31 个场景，共按默认属性定位 250 个位置，保留 35 个运行时位置。S19 的不完整绑定仍单独提示。S24 的相机、空路径、绑定和非空对照详见[相机路径](camera-paths.md)。
