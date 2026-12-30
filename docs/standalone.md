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
4. Ctrl+S 另存到源工程之外的新目录，再次打开时，导出的视频成为新工程的原片。不会向原文件写入剪辑点。当前窗口内可继续撤销和返回原片。独立工程的自动恢复另行推进，关闭时请留意未保存提示。

### 文件与编码

- 每份 MP4 源片及结果上限为 1 GiB。读取时制作独立快照，分析 `mvhd`、`tkhd`、`hdlr` 和样本计数。时长使用视频轨展示时间。时长未给出的文件只能读取起始帧和原样保存。封面支持 JPEG、PNG、GIF、BMP，读取首帧，未替换时原样保存。
- 时间选区变化时编码为 H.264、YUV 4:2:0，CRF 17，音频用 AAC。要求偶数宽高、一条视频轨、最多八条音轨且没有其他轨道。仅更改保留的音轨时复用完整视频码流。重封装和转码不保留源 MP4 的章节和附加元数据。帧边界、色域和有损编码都可能改变结果。取帧使用指定时刻或之后第一帧，靠近结束时若已无下一帧，按平均帧间隔重试并报告实际 seekMs，不等同于可变帧率的精确时间戳。
- 只写入 `project.json` 声明的视频、封面和工程描述。未编辑的 JSON 字段保留原始表示，移除 `workshopid`、`workshopurl` 和 `publishedfileid`，缺失时补齐 `general.properties`。新建 MP4 工程采用本机样本中的配色键和版本字段。先在同级临时目录写完整再改名。不把同目录的其他私人文件一并导出。
- [CLI / MCP 命令和示例](tools.md#独立-video-壁纸12-个)共用同一个文档实现。MCP 由启动者指定读写根及可选的播放器。预览使用单独命名的原生窗口及指定窗口捕获。不会自动播放工坊样本。播放器未启动、窗口不可用或取帧失败时明确提示。

### 验证方法

- `tests/tst_standalone.cpp` 使用 25 fps 的自建运动图形，检查非关键帧剪切的首、中、末帧，双轨选择、静音、取消、替换和撤销。覆盖 BOM、CRLF、转义重名键、中文子目录、越界路径、损坏或缺失封面、保存失败与源目录防覆盖。
- `tools/verify_standalone.py` 用各自独立的 CLI/MCP 根目录复测 15 个实际工程，原始 MP4 合计 4,173,223,534 字节。8 个 GIF、7 个 JPG，11 个项目各有一条 AAC 音轨，4 个没有音轨。逐一对照原片字节和封面、首尾取帧、元数据修改、300–1300 毫秒静音裁切、撤销重做、新目录保存和重开后的帧摘要。15 个片段实测均长 1,000 毫秒。最后一次取帧请求的回退最大为 42 毫秒。
- `tools/verify_standalone_native.py` 使用本地生成的 640 × 360、24 fps、四段背景色的无声片。导出的两秒选区只应出现源视频 24–71 帧。根据标记亮度测形状，另测背景 RGB 和标记中心，核对捕获帧和导出 PNG。开发构建 CLI 与 MCP 串行采集 238 帧，两者都到达两端位置，未出现被裁去的背景色。测点最大通道差 1，形心最大误差 0.14 px。连续两次循环起点相隔 2,083–2,097 毫秒，存在播放及采样开销。此结果只适用于该试片，未证明无缝循环、音视频同步、HDR 或所有显卡解码表现。
