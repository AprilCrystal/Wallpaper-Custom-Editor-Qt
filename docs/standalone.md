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
