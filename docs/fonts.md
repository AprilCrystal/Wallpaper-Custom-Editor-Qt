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

## 0.20.2 原生对照

以 1,024 × 1,024 的专用场景放置 16 个独立文字标记，白字、暗绿色背景和黑色画布三者分开测量。12 张图包含八种字体、单行到三行、正负字距与行距、三种水平和垂直锚点组合。每次使用同一播放器的一个命名窗口，连续六帧相同才记录。只在本地使用引擎资产和系统字体。

- 静态字号按实测采用每 72 磅对应 300 个场景像素，绕基线补偿 Qt 整数栅格字号。初测显示行高和字形锚点有不同的度量。对可用的 [OpenType hhea 表](https://learn.microsoft.com/en-us/typography/opentype/spec/hhea) 检查版本、长度、单位、升部、降部和行距后独立求值。Consolas 的 Windows 升部与 hhea 相差明显，8bitOperator 的行距使两者单行背景高度相差约 46 像素。异常表回到 Qt 排版度量。
- 行背景计入最后一行的额外行距。下边锚点按最后一行基线和降部定位，中心锚点按升部和前面各行的高度定位。横向按字形可见右边界对齐，末尾有空格时保留前进宽度。以上均为本机控制图推断，不是官方格式保证。
- 以同一批 192 个原生标记为基准，初始静态度量取自 0.20.1 单行图和调整字号前的 0.20.2 多行、附加及负间距图。下表中心按二值包围盒计算欧氏距离，边缘取最大绝对坐标差。IoU 按字形二值像素的交集除以并集计算。

| 指标 | 调整前 | 调整后 |
| --- | ---: | ---: |
| 字形中心偏差中位数 | 2.236 px | 0.500 px |
| 字形中心偏差 P90 | 6.483 px | 1.118 px |
| 字形中心偏差最大值 | 14.080 px | 1.581 px |
| 字形边缘最大差 | 27 px | 2 px |
| 背景边缘最大差 | 56 px | 2 px |
| 字形 IoU 中位数 | 0.4574 | 0.8137 |

最小 IoU 为 0.5051，出现在 8 磅、底部右对齐的 Segment7 数字。小字号、不同栅格器、描边、阴影、脚本动态字符串、混排和跨主机后备字体仍需原生核对。调整不替换字符串，不改已有字号和绑定，未编辑图层不会被重新排版写回。

## 复现

使用 Python 3、NumPy 和 Pillow。前三个变量指向本机选定的命令行程序、引擎资产和工坊样本目录，播放器必须已运行。各报告在已创建的 build 子目录中选新文件名。

```powershell
python -B tools/verify_fonts.py --exe $cli --assets $assets --source $samples --report build/font-audit.json
python -B tools/verify_font_alignment.py --exe $cli --assets $assets --report build/font-layout.json
./tools/verify_serial.ps1 -Player $player -Exe $cli -Suite fonts -CheckOnly
./tools/verify_serial.ps1 -Player $player -Exe $cli -Suite fonts -Report build/native-fonts.json
./tools/verify_serial.ps1 -Player $player -Exe $cli -Suite surfaces -Report build/native-surfaces.json
```

串行脚本用[命名互斥量](https://learn.microsoft.com/en-us/dotnet/api/system.threading.mutex)覆盖整轮采样，对专用测试进程、播放器身份和[属于该进程的预览窗口](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumwindows)做前后检查。只读检查不会启动预览。另一个进程持锁时，第二个只读检查实测已在启动前拒绝。互斥只覆盖使用该脚本的测试，不试图阻止用户操作其他程序。

## 发行目录复验

0.20.2 的 13 组 CTest 和干净 PATH 的 63 项 Qt 检查均通过，169 项 CLI 与 MCP 工具。解压版重新生成 12 张测试图，CLI 与 MCP 逐张比较静态像素、内容清单及打包字节后交替提交给单一原生播放器。192 项测量与最终构建的离线复算完全相同。额外 12 张混合模式图中，纯色及文字内部通道中位数误差最多 1 级。独立 Arial H 测试在保留小数字号后 IoU 为 0.9773、中心偏差 0.1195 px，早先中间构建的 1.0 不适用于发行版。

最终解压目录复测 31 个 Scene 的 317 个文本层、23 个含文本工程的实际编辑、2,800 个原有资源、686 个 TEX 和 25 个内嵌视频末帧。15 个独立视频的直接剪辑及导入 Scene 均通过。另复核了场景恢复和网页离线检查。0.20.2 ZIP 为 69,826,156 字节，SHA-256 为 `a1cdc410352db83f36340a8a44445388cb037c384ed32d427468f4e942d16d67`。
