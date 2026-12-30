# 独立 Video 与 Web 工程

## 来源与设计取舍

| 参考实现或规范 | 用途与边界 |
| --- | --- |
| [Shotcut v24.11.17，timelinedock.cpp 1804–1855](https://github.com/mltframework/shotcut/blob/v24.11.17/src/docks/timelinedock.cpp#L1804-L1855)，GPL-3.0-or-later | 用预览游标设入点、出点，提交后创建一条剪辑命令。这里单独编辑一个视频，暂不引入多轨联动和 MLT 依赖。 |
| [Kdenlive v24.12.0，clipmodel.cpp 155–244](https://github.com/KDE/kdenlive/blob/v24.12.0/src/timeline2/model/clipmodel.cpp#L155-L244)，GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL | 基于源片段校验时长、左右端点和撤销边界。标记以源视频时间为准，反复调整只对源片编码。 |
| [VS Code 1.96.4，textFileEditorModel.ts 496–548](https://github.com/microsoft/vscode/blob/1.96.4/src/vs/workbench/services/textfile/common/textFileEditorModel.ts#L496-L548) 和 [encoding.ts 434–505](https://github.com/microsoft/vscode/blob/1.96.4/src/vs/workbench/services/textfile/common/encoding.ts#L434-L505)，MIT | 文本工作副本、编码标记与未保存状态分开。识别 UTF-8 BOM 和换行风格，对二进制或不支持的编码保持字节不变，避免误写。 |
| [VS Code 1.96.4，workspaceTrust.ts 797 起](https://github.com/microsoft/vscode/blob/1.96.4/src/vs/workbench/services/workspaces/common/workspaceTrust.ts#L797)，MIT | 浏览和修改源码不需要启动脚本。用户对本次原生运行单独授权，信任不从工程字段或最近记录继承。 |
| [Wallpaper Engine 网页环境](https://docs.wallpaperengine.io/en/web/first/environment.html) 和 [用户属性回调](https://docs.wallpaperengine.io/en/web/api/propertylistener.html) | 保持相对路径、属性名与类型。文件和目录属性是用户提供的运行时数据，保存时不递归复制这些外部目录。网页的实际运行环境由本机 Wallpaper Engine 提供。 |
| [FFmpeg n7.1，mov.c 的轨道类型](https://github.com/FFmpeg/FFmpeg/blob/n7.1/libavformat/mov.c#L759-L793)、[时间单位](https://github.com/FFmpeg/FFmpeg/blob/n7.1/libavformat/mov.c#L1860-L1875)与[轨道展示时长](https://github.com/FFmpeg/FFmpeg/blob/n7.1/libavformat/mov.c#L5384-L5424)，LGPL-2.1-or-later | 按容器的时间单位和轨道展示时长计算范围，读取音轨数量。限制嵌套深度、字段偏移和读取量。以实际解码和剪辑后重读为准。 |
| [FFmpeg 命令行](https://ffmpeg.org/ffmpeg.html)、[MOV 读取选项](https://ffmpeg.org/ffmpeg-formats.html#mov_002fmp4_002f3gp) 和 [协议范围](https://ffmpeg.org/ffmpeg-protocols.html#Protocol-Options) | 使用项目已部署的 FFmpeg 7.1 可执行程序读私有 MP4 副本并剪辑。限定本机输入，关闭外部轨道和绝对地址。未剪辑时原样复制视频，剪辑时重新编码并对照入点、出点、时长、帧内容与音频轨。分发约定见 [FFmpeg 说明](ffmpeg-notice.md)。 |

以上用于对照源码和交互，没有移植上述项目的代码或资产。项目沿用 Qt Widgets、C++17 和 MIT-NoClaude。

## 样本与验收设计

本机按目录读取 `project.json`。15 份 Video 都引用包外 MP4，各有一个封面，8 份 GIF、7 份 JPG，均包含 `schemecolor`。1 份 Web 有入口 HTML、独立 CSS、两份 JS 和一份 GIF 封面，属性共 12 项。先检查这些工程的声明与字节，不运行工坊网页或自动播放原视频。

- 保留 `scene_open`、主窗口普通打开与 `video_import` 的转场景方式。直接编辑使用独立文档、撤销栈和新目录导出，不向任何来源目录写入。检查原项目改动、重开路径、非 ASCII 文件名、重复或缺失引用、硬链接、目录联接、越界、未编辑脚本和未知字段。
- 视频提供真实取帧、剪辑范围、还原、换片、工程描述及控制项。对照无损直拷和重编码两条路径，使用自建分段色块和移动标记验证剪辑起止。静音原生试片仅使用程序生成的几何图形。
- 网页提供离线文件列表、源码与工程属性编辑、依赖检查、另存和显式可信预览。文件清单和静态检查不能证明脚本无害，不能阻止受信任的动态脚本自行请求网络。检测到外链时明确说明，编辑器不会下载外部内容。
- 原生预览沿用命名窗口、播放器身份校验、独占串行命令和指定 HWND 的 WGC 采集。独立试片和自建离线页面对照指定区域的像素及时间变化，导出后重新打开再测。对普通工坊项目仅承诺已验证的静态检查和往返。

## 0.19.0 视频工程

### 使用方式

按 **Ctrl+Shift+V** 选择 Video 的 `project.json` 或本地 MP4，打开独立窗口。主窗口的场景、选层和撤销历史继续保留。要在视频上叠加粒子、图层和效果，仍用 **Ctrl+Alt+V** 导入场景。两种入口的保存格式不同。

1. 在原片时间尺上拖动或输入时间码。使用 I 设入点，O 设出点。也可直接在下方两栏输入毫秒或 `时:分:秒.毫秒`。选区包含入点，截止于出点之前。可保留所有音轨、选择单条或静音。
2. 应用剪辑后，左上角切换原片和剪辑结果。再次修改始终从原片生成。选择全片并保留全部音轨会恢复原始字节。每次成功应用记一次撤销，取消或失败保留旧结果。
3. 右侧编辑标题、说明和标签，每行一个标签。应用信息后可更换封面，F8 编辑已有用户属性，F5 在指定的 Wallpaper Engine 播放器中预览。视频可能发声。只预览可信内容，停止播放后可继续修改。
4. Ctrl+S 另存到源工程之外的新目录，再次打开时，导出的视频成为新工程的原片。不会向原文件写入剪辑点。当前窗口内可继续撤销和返回原片。0.19.2 提供[独立工程自动恢复](recovery.md)。在已应用修改后按 Ctrl+Alt+S 创建手动记录，关闭编辑窗后按 Ctrl+Shift+O，选择对应工程类型。

### 文件与编码

- 每份 MP4 源片及结果上限为 1 GiB。读取时制作独立快照，分析 `mvhd`、`tkhd`、`hdlr` 和样本计数。时长使用视频轨展示时间。时长未给出的文件只能读取起始帧和原样保存。封面支持 JPEG、PNG、GIF、BMP，读取首帧，未替换时原样保存。
- 时间选区变化时编码为 H.264、YUV 4:2:0，CRF 17，音频用 AAC。要求偶数宽高、一条视频轨、最多八条音轨且没有其他轨道。仅更改保留的音轨时复用完整视频码流。重封装和转码不保留源 MP4 的章节和附加元数据。帧边界、色域和有损编码都可能改变结果。取帧使用指定时刻或之后第一帧，靠近结束时若已无下一帧，按平均帧间隔重试并报告实际 seekMs，不等同于可变帧率的精确时间戳。
- 只写入 `project.json` 声明的视频、封面和工程描述。未编辑的 JSON 字段保留原始表示，移除 `workshopid`、`workshopurl` 和 `publishedfileid`，缺失时补齐 `general.properties`。新建 MP4 工程采用本机样本中的配色键和版本字段。先在同级临时目录写完整再改名。不把同目录的其他私人文件一并导出。
- [CLI / MCP 命令和示例](tools.md#独立-video-壁纸12-个)共用同一个文档实现。MCP 由启动者指定读写根及可选的播放器。预览使用单独命名的原生窗口及指定窗口捕获。不会自动播放工坊样本。播放器未启动、窗口不可用或取帧失败时明确提示。

### 验证方法

- `tests/tst_standalone.cpp` 使用 25 fps 的自建运动图形，检查非关键帧剪切的首、中、末帧，双轨选择、静音、取消、替换和撤销。覆盖 BOM、CRLF、转义重名键、中文子目录、越界路径、损坏或缺失封面、保存失败与源目录防覆盖。
- `tools/verify_standalone.py` 用各自独立的 CLI/MCP 根目录复测 15 个实际工程，原始 MP4 合计 4,173,223,534 字节。8 个 GIF、7 个 JPG，11 个项目各有一条 AAC 音轨，4 个没有音轨。逐一对照原片字节和封面、首尾取帧、元数据修改、300–1300 毫秒静音裁切、撤销重做、新目录保存和重开后的帧摘要。15 个片段实测均长 1,000 毫秒。最后一次取帧请求的回退最大为 42 毫秒。
- `tools/verify_standalone_native.py` 使用本地生成的 640 × 360、24 fps、四段背景色的无声片。导出的两秒选区只应出现源视频 24–71 帧。根据标记亮度测形状，另测背景 RGB 和标记中心，核对捕获帧和导出 PNG。开发构建 CLI 与 MCP 串行采集 238 帧，两者都到达两端位置，未出现被裁去的背景色。测点最大通道差 1，形心最大误差 0.14 px。连续两次循环起点相隔 2,083–2,097 毫秒，存在播放及采样开销。此结果只适用于该试片，未证明无缝循环、音视频同步、HDR 或所有显卡解码表现。

### 解压版复验

独立目录 `wpe-tools-0.19.0-Windows-AMD64`，压缩包 69,323,687 字节，SHA-256 为 `5C74AD1138EB250C5A5366E1CACE0BDC8662911E9F58D736047F12EC3BD4EB69`。本机 13 组 CTest 通过，解压后 140 个文件、33 个 DLL。系统 PATH 下验证程序启动、三种主题、37 项 Qt 界面测试和 155 个 CLI/MCP 工具。

独立目录的原生验证采集 CLI 121 帧、MCP 123 帧，源片位置范围都在 24–71 帧，两端均被捕获。最大标记中心误差 0.14 像素，背景色测点最大单通道差 1，循环起点间隔 2,080–2,097 毫秒。Qt 工作室深色和经典浅色窗口另用 25 fps 的日落视频，静音截取第 1–3 秒，在各 53 次画面采样中，标记中心横坐标分别为 99.97–195.95 和 97.98–195.94，符合预设运动范围。两套截图已展示，用户视觉反馈待确认。

从解压版重复运行 `verify_standalone.py`、`verify_recovery.py --scope scene`、`verify_textures.py` 和 `verify_videos.py --scope video`。15 个 Video 工程的 4,173,223,534 字节视频和 15 份封面保持原样，静音截取 300–1,300 毫秒后均可重开。31 个 Scene 工程恢复后保留 2,800 个资源，686 个 TEX 的首帧和 25 个内嵌视频末帧与独立解码对照逐像素相同，15 个 Video 转场景的回归也通过。这些像素比较仅覆盖解码层。

## 0.19.1 Web 工程研究与验收设计

| 参考 | 采用的做法 |
| --- | --- |
| [VS Code HTML Language Service，htmlLinks.ts 110–162](https://github.com/microsoft/vscode-html-languageservice/blob/32ce75993faf735514647fe5bc4ae8491fbb259e/src/services/htmlLinks.ts#L110-L162)，MIT | 解析标签和实际路径属性，定位到源码，区分 base、资源引用与页面锚点。 |
| [VS Code CSS Language Service，cssNavigation.ts 125–165](https://github.com/microsoft/vscode-css-languageservice/blob/3ea99471871322807a77aba16921342aabd0fe46/src/services/cssNavigation.ts#L125-L165)，MIT | 先提取引用，再根据样式表位置解释相对地址。识别内嵌数据和外部 URL，扫描不访问网络。 |
| [HTML 文档基址](https://html.spec.whatwg.org/multipage/urls-and-fetching.html#document-base-urls)与 [CSS 相对 URL](https://www.w3.org/TR/css-values-4/#relative-urls) | 区分 HTML、内嵌样式和独立样式表。路径只与本次工作副本内的文件名比较，绝不依靠外部文件是否存在来消除告警。 |
| [Tree-sitter HTML 0.23.2](https://github.com/tree-sitter/tree-sitter-html/blob/5a5ca8551a179998360b4a4ca2c0f366a35acc03/grammar.js#L62-L137) 与 [CSS 0.23.2](https://github.com/tree-sitter/tree-sitter-css/blob/c0d581e32d183a536731ed6c3a72758b27e20411/grammar.js#L434-L449)，均为 MIT | 复用现有 Tree-sitter 运行库与 JavaScript 语法。编译按提交和 SHA-256 固定的 C 解析器，分别随包保留许可证。不启动语言服务器、网页或 npm 安装脚本。 |

本机样本只有一个 HTML 入口、一个外部样式表、两个独立脚本、GIF 封面及工程描述。其中一份 6,101,680 字节的脚本只有两处 CRLF，最长行超过 610 万字符。普通文件直接打开，超长文本按页查看，修改时保留原 BOM、未编辑换行和原有资源。二进制文件不能作为文本重写。离线检查须分别报告缺失、未知或运行时引用、外链和越界路径。用户显式信任本次预览后，才把单独的副本交给原生播放器。实际工坊 Web 工程只做离线验证。

### 离线往返与原生对照

`tools/verify_web.py` 在两份独立可写目录中检查各项 CLI 与 MCP 输出。工坊工程的 5 个资源合计 6,957,100 字节，4 个源码文件分 27 页读完，原样导出后逐字节对照。再修改样式表、脚本、标题和一个布尔属性，撤销重做并重新打开。原始 12 项属性、原文换行和其他文件按预期保留。独立试件覆盖硬链接拒绝、排除目录、越界和缺失路径。工坊脚本没有执行。3 条本地引用可定位，2 条运行时引用保留待解析，超长脚本标为跳过静态分析。

`tools/verify_web_native.py` 仅使用自建离线 HTML、CSS、JavaScript 和属性，先不带 `--player` 核对 CLI 与 MCP 的四文件摘要，再指定正在运行的播放器串行测量。640 × 360 的页面在左侧用原生属性监听器设置颜色，右侧每 400 毫秒切换一次 CSS 类。静态色卡使用四组明确指定的常量。MCP 路径还核对实际播放目录的四文件内容。

首次直接比较 CSS 数值时发现颜色偏差，随后在同一窗口提供常量色卡，将参考颜色和几何布局分开验证。两轮各跳过 2 帧启动画面，各 31 个有效 WGC 帧，采集与 PNG 完整性通过。全帧与固定色样组成的预期矩形逐像素一致，切换间隔 363.34–426.67 毫秒。标称 `#33cc66` 实测为 RGB(102, 201, 113)，最大单通道偏差 51。颜色管理是可能原因，未确定具体处理环节，未改动显示设置或播放器，也未对采集帧补偿。以上数据只覆盖此页的监听器、布局和定时器，不涵盖任意网页、网络或工坊效果。

### 使用与依赖边界

按 Ctrl+Alt+W 创建 Web 工程，或按 Ctrl+Shift+W 选择专用目录的 project.json。左侧添加或导入文件，选中后可替换、移除或把 HTML 设为入口。中间按 Ctrl+F 查当前页，F3 和 Shift+F3 切换结果。用 Ctrl+Enter 应用当前页作为一次可撤销修改。未应用的源码或工程信息会锁住其他修改，避免切换时丢失。下方显示从入口发现的引用，双击跳回源码。右侧沿用工程标题、说明、标签和封面。F8 编辑已有控件，F5 每次都需确认信任。Ctrl+S 把独立副本写到新目录。

- **范围**　工程目录递归读取支持的网页文本、图片、音视频、字体与常用数据文件，保留未静态引用的资源。排除隐藏项、node_modules、__MACOSX 和未支持扩展名，汇报略过项数。完整扩展名见 [web.cpp](https://github.com/AprilCrystal/Wallpaper-Custom-Editor-Qt/blob/main/src/project/web.cpp)。导出前核对文件树。路径只允许项目内相对路径，拒绝符号链接、目录联接、非唯一文件及命名冲突。最多 4,096 个资源、256 MiB、目录深度 32 及 8,192 个遍历项。
- **文本**　UTF-8 文件上限 16 MiB，保留 BOM，按 LF 归一后的 UTF-16 单位定位。修改时只重写变动范围。界面每页最多 65,536 个单位，超长行也可分段或跳转。跨页代理对完整显示。分段文件不开启可能误报的单页语法检查。非 UTF-8、含 NUL 或不适合文本控件的内容只保留原字节。
- **检查**　离线解析 HTML、CSS、JS 的常用字面量引用以及 JSON 语法，识别首个 base、相对路径、模块与页面基准、编码路径和大小写。脚本的运行时取值、外链、缺失、越界、属性绑定分别处理。单份源码超过 1,048,576 个 UTF-16 单位、解析超时或工程检查达到上限时报告不完整。入口检查最多追踪 8,192 条引用。同一脚本在不同页面重复加载时仅跟踪首次发现的上下文。动态地址、模板语言、复杂转义和内联样式仍可能漏报。未发现静态引用不表示资源无用。
- **原生播放**　发现明确越界或非法引用时拒绝启动，允许另存以便修复。按 F5 前核查来源，只有受信任的本地项目适合运行。网页可联网、执行代码、播放声音。编辑器不解析执行脚本，不承诺网页隔离。只将当前副本交给手动指定的 Wallpaper Engine，窗口静止时保留最后一幅原生画面。CLI 与 MCP 操作见 [工具文档](tools.md)。

### 网页编辑窗验证

两套布局均核对了 1,120 × 600 及 900 × 500 逻辑像素窗口的操作范围、超长文件、双击定位、输入草稿保护、Ctrl+Enter、撤销重做、入口切换、越界拦截、保存重开和保留原场景。工作室深色实窗采到橙色 23 次、绿色 23 次、7 次状态转换，经典浅色为 23 次、24 次、8 次转换。这里只统计控件的定时观察，可能重复同一原生帧。两张截图已展示，用户视觉反馈待确认。

### 0.19.1 发行结果

独立解压目录 `wpe-tools-0.19.1-Windows-AMD64`，压缩包 69,602,391 字节，SHA-256 为 `4ACA08A15539DBC6C9F3317E15B0007D10E6F9255EED53D17EA97B08234AFAB1`。13 组 CTest、系统 PATH 下 33 个 DLL、142 个文件、165 项工具、39 项界面测试和三种主题启动已复核。解压目录自行重复了真实 Web 工程离线检查。自建页面复验 CLI 31 帧和 MCP 30 帧，同帧对照最大差 0，CSS 数值与实际像素最大单通道差 51，切换间隔 373.34–420.02 毫秒。

0.19.1 解压版另行完成全库回归。31 个 Scene 经恢复和重开保留 2,800 个资源。686 个 TEX 首帧和 25 个视频末帧均通过像素核对。15 个独立视频合计 4,173,223,534 字节，原片、封面、静音选段及撤销重做均已验证，另测 15 个 Video 转场景。真实 Web 工程仅做离线验证。
