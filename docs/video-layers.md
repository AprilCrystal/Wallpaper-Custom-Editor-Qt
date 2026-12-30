# MP4 与 Video 转 Scene

## 使用和边界

- 从「打开」选择 MP4 或 Video 项目的 project.json，新建同尺寸 Scene。也可以从「导入视频」或 Ctrl+Alt+V 追加视频。拖入 MP4 在空白窗口新建，在已有场景追加。图层缩略图角标标明视频。现有层变换、效果、遮罩、F5 原生预览和独立导出照常使用。
- `scene_open` 可接收 MP4、Video 工程目录或 project.json，`video_import` 追加到当前文档。操作成功后选中该层。只读取显式选择的本机文件或同目录 MP4，拒绝链接、设备名、跨目录引用、损坏容器、无可解码视频流和超限文件。异常情况下保留上一个文档和撤销状态。
- 最大 1 GiB，单边 16–8192，最大面积 32 Mi 像素。文件按 4 MiB 分块暂存，撤销记录与文档共享快照。TEX 只有单页单级未压缩视频可超过 256 MiB，包总长度仍受 32 位相对偏移限制。需要足够的临时磁盘空间。编码尺寸不含旋转或非方形像素修正。离线测试只确认解码，播放器的格式支持取决于安装环境。
- 新建项目只引用视频和新建的场景资产。原 Video 工程元数据和发布身份保留在原目录。未剪辑或替换原音轨，预览应用不主动读取系统声音。

## 开发前核对

- [Shotcut 24.11.17](https://github.com/mltframework/shotcut/tree/7e2b13eafe68dfe3ff62f9d35ef2d9135dae808a) 的 [MainWindow::openVideo](https://github.com/mltframework/shotcut/blob/7e2b13eafe68dfe3ff62f9d35ef2d9135dae808a/src/mainwindow.cpp) 和 [Controller::open](https://github.com/mltframework/shotcut/blob/7e2b13eafe68dfe3ff62f9d35ef2d9135dae808a/src/mltcontroller.cpp)，源文件采用 GPL-3.0-or-later。参考其将文件选择、媒体探测、工程尺寸和轨道编辑分开处理的方式。新工程按视频像素尺寸创建，向已有工程添加图层保留原画布。没有引入 MLT 或复制 Shotcut 代码。
- [FFmpeg 7.1 MOV 读取器](https://github.com/FFmpeg/FFmpeg/blob/b08d7969c550a804a59511c7b83f2dd8cc0499b8/libavformat/mov.c) 的 mov_read_ftyp、mov_read_header 和外部引用处理。该文件 LGPL-2.1-or-later，[分发构建的许可另计](ffmpeg-notice.md)。继续通过独立的 FFmpeg 进程解码第一条视频流，禁止外部轨道和网络，不解码音频。探测时用单帧 framecrc 输出取得编码尺寸，必须实际解出视频帧。原视频整体嵌入，不转码。
- 本地 15 个 Video 工程都直接引用同目录 MP4，约 18–842 MiB。包括以 QuickTime 品牌标记的 MP4。不能只接受 isom，不能把封面流当作有效视频，也不能只靠扩展名或 ftyp 判断可播放。
- 参考已有 Scene 的内嵌视频。S05 包内的四个视频采用 TEXV0005、TEXI0001、TEXB0003、标志 34、单页单级、未压缩的视频载荷。模型引用材质，材质使用 genericimage2 和 VERSION 2。原生播放需验证新生成的 Scene，不凭解码器支持推测播放器支持。

## 0.11.2 验收

- 代码 `83c4380`，Windows x64 Release。CTest 6/6，干净 PATH 校验 82 个工具、两套布局和跟随系统启动，发行回归 11 项通过。视频层界面专项 4/4，两套实窗已获用户确认。独立解压目录 `dist/wpe-tools-0.11.2-Windows-AMD64`，本机 ZIP SHA-256 为 `19488F0C0A231291FD816BDAD7A5B61ED84E23483433A89E83DCF0E24FB7B380`。
- `tools/verify_videos.py --exe <exe> --assets <assets> --source <workshop> --report <report.json>` 分别用 `--scope video` 和 `--scope scene`。CLI 与 MCP 对 15 个 Video 工程同时验证直接 MP4、项目引用、变换、组件、效果、导出和重开。4,173,223,534 字节视频原流逐块相等，15 个首帧与 250 ms 帧有差异。两个工具宿主中最高工作集 131 MiB，不含解码子进程。31 个 Scene 追加合成视频，撤销重做、重开和原有 2,800 个未编辑条目校验通过。损坏容器、跨目录、设备名、外部 URL、虚假索引和源文件变更回归通过。
- `tools/verify_textures.py` 对 686 个 TEX 首帧、25 组图集末帧核对通过。独立原生验收用上面的视频脚本指定 `--player <player>`，在用户指定播放器上串行打开新建工程导出件。CLI 和 MCP 各测得 17 帧同时满足左半幅红蓝切换、右侧黑色遮罩、绿色前景及 12 根原生音频条，并记录四次连续色彩状态。解压版复测结果相同。没有据此推断 15 部影片都能在所有机器原生播放、与官方编辑器逐像素相同或真实音乐响应已通过。
