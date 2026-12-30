# 0.20.1 图层混合

## 编辑

选择图片、视频纹理、纯色或文本图层，在属性面板的“不透明度”下方选择混合模式。锁定图层和未知模式只读。编辑已有绑定只改存档默认值，脚本或属性在播放时仍可覆盖它。Ctrl+Z、Ctrl+Y 或命令 `scene_undo`、`scene_redo` 也会刷新场景缩略图和当前静态合成。原生编辑仍由同一个已选安装目录的 Wallpaper Engine 重新加载快照。

[图像图层](https://docs.wallpaperengine.io/en/scene/assets/image.html)的 `colorBlendMode`、材质中的 `blending`、[混合效果](https://docs.wallpaperengine.io/en/scene/effects/effect/blend.html)的通道参数各自独立。此处只改图层字段。新增、启用或重排多通道效果仍用效果面板。原生动态和导出不使用静态运算生成的替代贴图。

## 开源研究和技术取舍

- [Krita 5.2.9 的通道函数](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/pigment/compositeops/KoCompositeOpFunctions.h#L224-L244)和[源色、目标色及覆盖率的处理](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/pigment/compositeops/KoCompositeOpGeneric.h#L38-L94)，LGPL-2.1-or-later。借鉴把颜色计算和透明度处理分开的组织方式。
- [Qt Base 6.10.0 的栅格合成](https://github.com/qt/qtbase/blob/v6.10.0/src/gui/painting/qcompositionfunctions.cpp#L1468-L1520)与[正片叠底中透明度与覆盖率的处理](https://github.com/qt/qtbase/blob/v6.10.0/src/gui/painting/qcompositionfunctions.cpp#L1641-L1669)。源码头列出商业授权、LGPL-3.0-only、GPL-2.0-only 或 GPL-3.0-only。当前项目链接原有 Qt 6.12.1，并使用 [QPainter 的公开接口](https://doc.qt.io/qt-6.12/qpainter.html#CompositionMode-enum)。以上只参考设计和行为，未移入参考源码。
- 在手动选择的本机资产中核对 `shaders/common_blending.h` 的编号和分支，用现有原生播放器读取自制色卡。没有修改、复制或分发引擎着色器。自写计算仅服务于静态辅助画布与拖动代理。

## 受测行为

| 编号 | 操作 | 观察与边界 |
| --- | --- | --- |
| 0、1、2、6、7、11、13、18、19 | 正常、变暗、正片叠底、变亮、滤色、叠加、强光、差值、排除 | 常规图像用 Qt 栅格操作。部分模式同一名称的透明度处理仍有差异 |
| 3、4、8、9、12、14–17、20–25 | 通道运算 | 加深、减淡要单测纯黑与纯白。9 在插值之前限制通道上界，31 在之后。受测条件下 4 和 20 相同 |
| 5、10 | 逐通道最小值和最大值 | 图片和纯色层在透明度为零时仍可显示。隐藏请取消“可见”。文字的字形覆盖率仍生效 |
| 26–29 | 色相、饱和度、颜色、明度 | 静态计算使用 HSL，单独测无彩色输入 |
| 30、31、32 | 着色、相加、底色加乘积 | 保留原编号。不能把这些值当作一种加法 |

对图像整数平移直接读取未预乘 RGBA。旋转、缩放和裁切由 Qt 对可见范围分条栅格化，每条上限约 100 万像素。拖动期间使用缓存代理，只合成视口内的部分。画布变换、抗锯齿、遮罩、材质、HDR 和脚本会影响真实结果。透明背景时保留可供后续叠放的预乘 Alpha，当前没有原生透明背景逐像素标定。

## 验证

- 31 个原包共 1,229 个对象，915 个图片或文字表面。所有 84 个原先使用非默认模式的图层，以及其他默认样本，共改动 112 个图片类图层、25 个文字层。24 组先锁定再验证拒绝修改，另有 7 组在临时副本上显式解锁后重新上锁。回包后所有非目标字段未变，目标对象外的场景字节和 2,800 个资源未变。CLI 与 MCP 输出相同。旧版有两条已绘制层的混合回退说明，未把所有未绘制的载体和隐藏图层也计入。
- 自制 768 × 544 图片色卡按 0–32 排列 33 行，另有一行底色校准。每行 12 对颜色，输入 Alpha 取 255、128、61、0，整层透明度取 1、0.47、0、0.01。两种协议均从新场景开始，导入、设置、撤销重做、另存、重开并串行播放。每张采六个连续稳定的原生色块读数。6,336 个唯一测点中，旧版静态单通道误差超过 2 的有 1,527 个，最大为 255。新版最大为 2，其中 5,587 个测点 RGB 相同。两种协议的包内容和原生色块读数相同，并与直接写入数值的对照工程一致。没有把色块中央取样称为全帧逐像素等价。
- Qt 两套实窗测试覆盖下拉框、提示、缩略图、撤销和重做。工作室深色、经典浅色实窗用户反馈「通过，保留这版」。另测裁切、旋转、零透明度、透明背景、脚本和未知编号。
- 单独建立纯色与 Arial 文字小工程，对 33 个编号各检验图层透明度 1、0.47 和 0，另放两块隐藏的 5 和 10 以及一格底色。两种协议采 12 张色卡，每张 6 个稳定帧。试验先在正常模式下分别确定实心笔画和色块，向内缩两个像素后取各模式对应区域的通道中位数，最大差异 1 级。两个隐藏图层均未出现内容。采样排除了窗口圆角。CLI 和 MCP 的场景包和各单元内部原生 RGB 一致。
- 单独测得纯色基准轮廓交并比为 1，中心差为 0。普通模式下 Arial 20 点 H 的静态与原生字形交并比为 0.5714，中心距离约 3 像素。混合后的字色正确并不代表排版相同。1–30 和 32 的不透明底色实测符合先按覆盖率计算文字与背景的颜色，再以覆盖率平方插值的近似。5、10 跳过第二次透明度插值，31 的表现符合直接加色。推断只用于静态辅助显示。没有用整块字形边界矩形替代实际字形。

## 复现

前三项命令均从当前本机选择的路径读取素材，仅在临时目录建立副本。后两项需要已运行且空闲的原生播放器，逐一运行。Python 依赖 Pillow，纯色和文字测试另用 NumPy。示例中的 `$cli` 指向解压版 `wpe-tools.exe`，`$assets`、`$samples`、`$player` 分别指向引擎的 assets、样本父目录以及正在运行的播放器程序。

```powershell
python -B tools/verify_blend_layers.py --exe $cli --assets $assets --source $samples --report build/blend-layers.json
python -B tools/verify_blending.py --exe $cli --assets $assets --player $player --report build/blend-palette.json
python -B tools/verify_blend_surfaces.py --exe $cli --assets $assets --player $player --report build/blend-surfaces.json
```

## 0.20.1 本地发行验收

- 保留 `dist/wpe-tools-0.20.1-Windows-AMD64`。ZIP 共 69,751,964 字节，SHA-256 为 `5B7CE96F7D689176DFD3DB9F1ED45AD7246C571357FC79A9E8F068FECAA01D0E`。没有创建公开 Release。
- 13 组 CTest、干净 PATH 下 59 项 Qt 测试、168 个 CLI/MCP 工具。解压版 143 个文件，包含 5 个 EXE 和 33 个 DLL。未在第二台独立 Windows 主机上验证。
- 解压版逐一复测 8 张图像和 12 张纯色、文字测试图，报告与构建版相同。重新验证 31 个场景的 137 次混合模式修改和锁定限制，2,800 份未编辑资源保留。另测 31 包备份恢复、686 个 TEX、25 个末帧、15 个视频直编与转场景，以及一个网页工程的离线引用。
