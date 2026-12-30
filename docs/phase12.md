# 阶段 12 · 文本、原生图层与素材

## 开发前的参考与取舍

- [Godot 4.4 Label](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/gui/label.cpp) 与 [LabelSettings](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/resources/label_settings.cpp)，MIT。借鉴段落排版、字体度量与样式变更分开处理的方式。这里通过 Qt 文本布局测量并绘制，存储原生字段，避免把自动生成的字形转换为贴图层。
- [Godot 4.4 DependencyEditor](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/editor/dependency_editor.cpp)，MIT。参考将引用、当前来源、文件选择和确认修复分开的做法。工坊包不可写，补入资源与改引用要能撤销，不能默认改写所有同名引用。
- [Krita 5.2.9 KisNodeManager](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/ui/kis_node_manager.cpp)，GPL-2.0-or-later。参考创建图层后激活该层以及命令管理的交互。使用现有 Qt 文档和撤销栈。以上均为结构与交互参考，未移入第三方源码或依赖。
- 核对官方[文本图层](https://docs.wallpaperengine.io/en/scene/assets/text.html)、[ITextLayer](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/ITextLayer.html)、[素材概览](https://docs.wallpaperengine.io/en/scene/assets/overview.html)和[效果说明](https://docs.wallpaperengine.io/en/scene/effects/introduction.html)。文本对齐由起点决定，间距分字距和行距，边距用于给效果留空间。纯色和合成层使用引擎原生模型，动态画面沿用真实播放器。

## 现场数据

31 个 Scene 含 317 个文本、79 个纯色模型和 39 个合成模型实例。文本有 292 个水平和垂直居中，另 25 个使用靠边对齐。兼容单值边距和双值向量，参数可以包着脚本、绑定或其他未知字段。指定安装目录下的模型分别使用 solidlayer 和 passthrough。系统别名在样本中有 Arial、Consolas 和 Comic Sans MS。

在独立空白工程内放置三个文本，使用同一播放器串行测量。640 × 360 原尺寸时 Roboto Mono 的 WPE 三字在 12 点、每侧 4 像素边距下背景宽 94 像素，去掉边距变为 86 像素，字距增加 10 像素后宽 114 像素。把 size 从 200 × 90 改成 80 × 20 不改变字形。1920 × 1080 工程缩至 640 × 360 时，32 点、每侧 12 像素边距为 84 像素宽。结合实际字体度量，在这一环境下按每点 4 场景像素估计。垂直位置仍受字体度量和原生栅格化影响。Qt 静态排版只用于辅助编辑。

S24 的 1293 使用引擎库 Segment7Standard.otf。原始默认值带 U+FF1A，该字体的 cmap 有 U+003A、无 U+FF1A。保留文本、脚本和属性绑定。单层预览给出缺少的字形数和最多 12 个编码。此结果不能推断脚本运行后会显示相同的字形。

## 图层验收

- 通过 CTest 6 组、工具目录 88 项、两套真实 Qt Windows 布局的草稿、应用、取消、撤销重做、保存重开专项。用户已确认字体、排版与纯色层窗口。
- `tools/verify_design.py --exe <exe> --assets <assets> --player <player> --report <report.json>` 用主动指定的运行中播放器串行验证。640 × 360 自建工程先导出再打开，居中、左上、右下各测 CLI 和 MCP。6 轮各有连续 3 次稳定测量。原生纯色矩形 240 × 112 中心覆盖的 100 × 64 区域由原生 tint 从 RGB (64,64,64) 变为 (64,0,0)，外部灰色不变。窗口底角有少量桌框像素，取样区域止于标记下沿以下 22 像素。Qt 文本背景、字形框与原生最大边缘差 3 像素。只适用于该字符串、字号和指定字体，不能推出任意字形、间距和动态脚本逐像素一致。
