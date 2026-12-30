# 阶段 12 · 文本、原生图层与素材

## 开发前的参考与取舍

- [Godot 4.4 Label](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/gui/label.cpp) 与 [LabelSettings](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/resources/label_settings.cpp)，MIT。借鉴段落排版、字体度量与样式变更分开处理的方式。这里通过 Qt 文本布局测量并绘制，存储原生字段，避免把自动生成的字形转换为贴图层。
- [Godot 4.4 DependencyEditor](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/editor/dependency_editor.cpp)，MIT。参考将引用、当前来源、文件选择和确认修复分开的做法。工坊包不可写，补入资源与改引用要能撤销，不能默认改写所有同名引用。
- [Blender 4.4.0 Image Operators](https://github.com/blender/blender/blob/05377985c527e36f04c241610e7332b7828e0cdf/source/blender/editors/space_image/image_ops.cc)，GPL-2.0-or-later。查看 image_replace_exec、image_reload_exec 对静态和视频源、缩略图及缓存失效的处理。WPE 单层替换将新文件写成独立模型与材质，不改动共享的旧数据。补回缺失文件则显示整个工程中受影响的图层。
- [Krita 5.2.9 KisNodeManager](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/ui/kis_node_manager.cpp)，GPL-2.0-or-later。参考创建图层后激活该层以及命令管理的交互。使用现有 Qt 文档和撤销栈。以上均为结构与交互参考，未移入第三方源码或依赖。
- 核对官方[文本图层](https://docs.wallpaperengine.io/en/scene/assets/text.html)、[ITextLayer](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/ITextLayer.html)、[素材概览](https://docs.wallpaperengine.io/en/scene/assets/overview.html)和[效果说明](https://docs.wallpaperengine.io/en/scene/effects/introduction.html)。文本对齐由起点决定，间距分字距和行距，边距用于给效果留空间。纯色和合成层使用引擎原生模型，动态画面沿用真实播放器。

## 现场数据

31 个 Scene 含 317 个文本、79 个纯色模型和 39 个合成模型实例。文本有 292 个水平和垂直居中，另 25 个使用靠边对齐。兼容单值边距和双值向量，参数可以包着脚本、绑定或其他未知字段。指定安装目录下的模型分别使用 solidlayer 和 passthrough。系统别名在样本中有 Arial、Consolas 和 Comic Sans MS。

在独立空白工程内放置三个文本，使用同一播放器串行测量。640 × 360 原尺寸时 Roboto Mono 的 WPE 三字在 12 点、每侧 4 像素边距下背景宽 94 像素，去掉边距变为 86 像素，字距增加 10 像素后宽 114 像素。把 size 从 200 × 90 改成 80 × 20 不改变字形。1920 × 1080 工程缩至 640 × 360 时，32 点、每侧 12 像素边距为 84 像素宽。结合实际字体度量，在这一环境下按每点 4 场景像素估计。垂直位置仍受字体度量和原生栅格化影响。Qt 静态排版只用于辅助编辑。

S24 的 1293 使用引擎库 Segment7Standard.otf。原始默认值带 U+FF1A，该字体的 cmap 有 U+003A、无 U+FF1A。保留文本、脚本和属性绑定。单层预览给出缺少的字形数和最多 12 个编码。此结果不能推断脚本运行后会显示相同的字形。

## 图层验收

- `tools/verify_design.py --exe <exe> --assets <assets> --source <workshop> --report <report.json>`。两端逐层读取 317 个文本，165 个用工程字体，147 个来自引擎，5 个为系统别名。17 个文本的存档默认值有字形缺失。23 个含文本的样本各修改一处字号，31 个均加入自建三种图层，核对撤销、重做、保存、重开与 2,800 个未编辑文件。另测脚本与用户绑定、未知字段、旧式单值边距、非法输入、字体嵌入、复用与回包。
- 通过 CTest 6 组、初版工具目录 88 项，加入素材管理后共 91 项、两套真实 Qt Windows 布局的草稿、应用、取消、撤销重做、保存重开专项。用户已确认字体、排版与纯色层窗口。
- `tools/verify_design.py --exe <exe> --assets <assets> --player <player> --report <report.json>` 用主动指定的运行中播放器串行验证。640 × 360 自建工程先导出再打开，居中、左上、右下各测 CLI 和 MCP。6 轮各有连续 3 次稳定测量。原生纯色矩形 240 × 112 中心覆盖的 100 × 64 区域由原生 tint 从 RGB (64,64,64) 变为 (64,0,0)，外部灰色不变。窗口底角有少量桌框像素，取样区域止于标记下沿以下 22 像素。Qt 文本背景、字形框与原生最大边缘差 3 像素。只适用于该字符串、字号和指定字体，不能推出任意字形、间距和动态脚本逐像素一致。

## 替换与修复验收

`tools/verify_replacements.py` 用同一组输入对比 CLI 和 MCP。缺失的模型、材质和贴图按引用关系逐层补回，共享文件关联两个图层，任意一个锁定都会阻止补入。只换一个图层时分配独立模型、材质与 TEX，文件名避开已存在和已引用的路径。保留旧资源，换素材后工程可能增大。另测越界目标、格式错误、锁定、缓存失效、图片与视频互换、撤销重做和保存重开。

31 个包按用户指定的资产目录检查，4,753 条包内引用、1,492 条引擎引用、53 条运行时引用，另 18 条编辑源有包内编译 TEX，找不到支持文件的依赖为 0。26 个包在可替换的原图层上测试，另 5 个包增加测试图层。导出、重开并按字节核对原有的 2,800 项。统计范围仅含声明的引用，脚本动态构造的文件名可能不在内。

独立双层工程先补入共用的红色贴图，再把左层换成蓝色。导出重开后在同一台机器用原生播放器串行测量，CLI 和 MCP 各连续 3 帧的左、右与背景采样分别为 RGB (18,36,238)、(224,24,32) 和 (0,0,0)。两套布局的依赖修复窗口均获用户确认。

## Windows x64 Release

代码 `a17a4bf`。本地保留完整解压目录 `dist/wpe-tools-0.12.0-Windows-AMD64` 和同名 ZIP。压缩包 66,079,723 字节，SHA-256 为 `0775981ff28a2951165a4b146af46e5b5fbeb35010c1d3d3ce065415546d60a6`。独立目录在只含 Windows 系统目录的 PATH 下通过 91 个工具检查、场景编辑与导出重开、三套布局与主题组合启动、11 项 Qt 测试。原有目录和 GitHub Release 未变动。

本版回归覆盖 31 个场景。686 个 TEX 解码像素与独立参考一致，25 个视频 TEX 的末帧也一致。检查 408 个活动遮罩槽并写入 38 次，原有资源 2,800 项保持不变，静态绘制失败 0 次。工程投影识别 246 个位置脚本，其余 39 个留给引擎。另用 15 个 Video 工程对比 CLI 与 MCP 的导入、视频原始字节与定位取帧。未据此推断完整场景与原生画面像素相同。
