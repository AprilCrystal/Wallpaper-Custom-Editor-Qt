# 0.20.2 字体检查与静态排版

## 研究与边界

- [Wallpaper Engine 的文字图层](https://docs.wallpaperengine.io/en/scene/assets/text.html)提供内置和导入字体，水平和垂直对齐都与图层原点相关。描边、模糊、阴影和 MSDF 由引擎渲染。静态检查始终以存档文字为输入，不执行脚本或覆盖用户属性。
- [Godot 4.4 的 Label](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/gui/label.cpp#L360-L391)，MIT。参考其分别处理排版度量、逐行基线与外框的做法。图层原点、字面轮廓和背景矩形各自测量。
- Qt Base 6.10.0 的 [QRawFont 字符检查](https://github.com/qt/qtbase/blob/v6.10.0/src/gui/text/qrawfont.cpp#L718-L750)、[QTextLayout 字形分组](https://github.com/qt/qtbase/blob/v6.10.0/src/gui/text/qtextlayout.cpp#L1010-L1056)和[应用字体回退表](https://github.com/qt/qtbase/blob/v6.10.0/src/gui/text/qfontdatabase.cpp#L2238-L2264)。上述 Qt 文件的许可选项为商业授权、LGPL-3.0-only、GPL-2.0-only 或 GPL-3.0-only。参考接口和行为，没有移入源代码或新运行库。产品继续链接 Qt 6.12.1。
- [QRawFont](https://doc.qt.io/qt-6.12/qrawfont.html) 可检查主字体是否覆盖码点。[QTextLayout](https://doc.qt.io/qt-6.12/qtextlayout.html) 与 [QGlyphRun](https://doc.qt.io/qt-6.12/qglyphrun.html) 能提供静态布局实际选用的字体和字形索引。按形状簇和实际分组报告后备字体，不假定每个字符恰好对应一个字形。不同平台的后备字体可能不同，不能把 Qt 的选择当作原生播放器使用的字体证明。

## 0.20.1 基线

- 31 个工程有 317 个文本，来自 27 个字体标识。165 层使用包内字体，147 层从用户指定的引擎资产目录取得字体，5 层使用已安装别名。本机资产目录有 11 个 TTF 和 4 个 OTF。独立 TEX 像素测试默认没有传入引擎目录，其中出现的系统替代说明并不代表实际工程缺失这些资源。
- 17 层的主字体缺少存档文字中的部分字符。11 层是 Segment7Standard.otf 缺少全角冒号 U+FF1A，其余涉及 Arial、Comic Sans MS、Monofur 和 Atami。S24 的 1293 是可复核的全角标点样本。半角冒号存在也不自动修改文字。
- 302 层为垂直居中、10 层顶部、5 层底部。296 层为水平居中、12 层右对齐、9 层左对齐。202 个字号写在绑定对象内。按所有文本统计，包括初始不可见和画布外的层。

## 操作和检查范围

打开“资源 → 字体检查”，按 Ctrl+F 查找图层、文件名、U+ 编码、实际排版字体或绑定。可只看需核对项。双击或点击“定位图层”会清除遮住目标的图层搜索条件并展开父组，保持图层显隐、锁定和文档历史。命令行与 MCP 共用 `font_check`，字段见[工具说明](tools.md)。

工程内字体优先，损坏或不可读时给出独立状态。未选择引擎目录时保留“待指定”，已安装的系统字体别名与临时系统替代分开统计。注册工程字体只用于当次检查或排版，同一路径按组处理，退出后卸载。主字体覆盖扫描原文，实际绘制和检查共用 Qt 行布局，只统计截断和省略后的可见行。忽略空白、控制符和选择符的单独字形，缺字样本保留补充平面码点，字形与 Unicode 码点数量不必相同。对无存档字符串的脚本层只列绑定，不执行脚本。

工作室深色、经典浅色均以 Qt 6.12.1 在 Windows 150% 显示比例验收。834 × 536 和 620 × 405 逻辑像素实测检索、空结果、只看问题、定位隐藏图层和文档未修改。两张实窗已收到用户“通过，保留这版”的反馈。示例中的 StationDisplay.ttf 是特意缺失的测试引用。
