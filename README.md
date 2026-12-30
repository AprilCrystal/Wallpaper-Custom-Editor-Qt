# Wallpaper Custom Editor Qt

WPE 是用 C++ 和 Qt 6 开发的独立 Windows 壁纸编辑器。双击 `WPE.exe`，按 `Ctrl+N` 新建场景或拖入 `scene.pkg`，在画布上点击图层并拖动，拖角柄缩放、圆柄旋转。右侧可设置精确变换、可见性、不透明度和文本。按 `Ctrl+Z` 撤销，`Ctrl+Y` 重做，`Ctrl+S` 另存到新包。工作室和经典两套布局均支持深色、浅色或跟随系统。

## 当前进度

**WPE 0.20.3 · Windows x64**　[下载 ZIP](https://github.com/AprilCrystal/Wallpaper-Custom-Editor-Qt/releases/download/v0.20.3/wpe-tools-0.20.3-Windows-AMD64.zip) · [源码与发行说明](https://github.com/AprilCrystal/Wallpaper-Custom-Editor-Qt/releases/tag/v0.20.3) · [验收记录](docs/release-0.20.3.md)

支持[相机路径与关键帧](docs/camera-paths.md)，共 172 个 CLI 和 MCP 工具。 按 `Ctrl+Shift+F10` 编辑正交相机的位置、缩放和播放队列。按 `F5` 用本机 Wallpaper Engine 预览。动态编辑可根据当前帧定位部分脚本移动、旋转或缩放的图层，重叠时用 `Shift+左键` [选择候选](docs/phase13.md)。

[字体检查与图层定位](docs/fonts.md)支持在“资源 → 字体检查”查看实际来源、静态排版后备字体及缺字，双击结果可定位图层。按 F5 查看原生效果。

右侧属性的“不透明度”下方可选择[33 种图层混合模式](docs/blending.md)。整张场景缩略图随编辑更新。

使用[增强版音频条的外部频谱纹理](docs/audio.md)时，在支持的图层按 F7，选取工程 TEX 或导入数据图。切回引擎频谱时保留绑定。按 F11 查看未绑定、外部纹理和引擎频谱等状态。

[独立编辑 Video 和 Web 壁纸](docs/standalone.md)时，按 `Ctrl+Alt+W` 新建网页工程，`Ctrl+Shift+W` 打开网页工程的 project.json，编辑 HTML、CSS 和 JS，双击引用定位文件。按 `Ctrl+Shift+V` 打开 MP4 或视频工程，选择入点和出点、音轨、更换封面。按 F5 原生预览，Ctrl+S 另存到新目录。只预览可信工程，网页代码可能联网。需要叠加图层和效果时，用 `Ctrl+Alt+V` 导入视频到场景。

场景编辑器支持新建文本、纯色和合成层，以及视频图层、原生组件、效果参数、顺序和遮罩绘制。按 `Ctrl+Shift+O` 打开[最近项目与恢复](docs/recovery.md)，按 `Ctrl+Alt+S` 创建手动备份。场景、视频和网页分别保存最近项目和恢复点，默认每 120 秒备份有变动的内容。先应用当前修改，恢复时选择对应的工程类型。视频会保留未剪辑的原片，恢复后仍可重新选段。请将恢复副本另存到新位置。

选中普通图片按 `Ctrl+Shift+F11` [创建骨架与动画](docs/tools.md#给普通图片添加骨架)。给骨骼图层换图会保留原网格、权重和动作。按 `Ctrl+F11` 编辑[已有骨骼、网格、权重和姿态](docs/puppet.md)。按 `F12` 编辑自定义效果，`Shift+F12` 新建。支持 [47 个原生模板与多通道效果](docs/effects.md)。 新建场景后按 `Ctrl+T` 添加文本，`Ctrl+Alt+T` 修改所选图层的样式。图层栏的 `＋` 按钮也可添加纯色和合成层。按 `Ctrl+I` 导入 PNG、JPEG 或 BMP，选中图片层，按 `Ctrl+Shift+F` 从指定的本机资产库添加效果并设置参数。按 `Ctrl+Shift+R` 只替换一个图层的图片或视频。用「资源 → 查看场景资产」检查缺失文件并查看会受影响的图层。上述编辑都支持撤销与重做。

按 `F11` 打开[音频响应](docs/audio.md)。选择图层的数值属性、声道和频段，用真实原生频谱驱动不透明度、亮度或效果参数。频谱读取需由操作者主动开启。按 `Ctrl+F10` 打开[粒子系统](docs/particles.md)。从指定资产目录添加基础粒子，编辑发射器、控制点、寿命、运动和嵌套子系统。多层共用文件时，修改只写入当前图层的对应分支。

原生播放前会核对粒子、子系统、材质和纹理。展开工程中手动放入的文件必须加入 `wpe-package.json` 清单后重开，否则不会进入播放器快照。可用「资源 → 查看场景资产」或 `asset_check` [核对缺失依赖](docs/native-preview.md#0151-启动前的粒子检查)。

按 `F10` 打开[时间轴](docs/timeline.md)，为图层、粒子实例或效果参数添加属性轨道。双击添加键，拖动菱形调整时间和值，拖动圆点改变切线。可设置循环、单次或往返播放。曲线显示存档数据。停止 F5 后，在「原生定位」中对可信场景按帧核对实际画面。应用整批修改后可在主窗口撤销。

按 `F9` 打开 [SceneScript 编辑器](docs/scenescript.md)，选择属性后可添加、查找、替换或解除脚本，修改脚本输入。按 `Ctrl+Space` 或 `Alt+/` 补全，`Ctrl+G` 跳转行，`Ctrl+S` 应用到场景。语法检查不执行代码。仅在可信工程上运行原生预览。停止预览后，在 F9 中按 `Ctrl+F9` 可对已应用的脚本[采样原生运行值](docs/scenescript.md)，对照存档值和工程默认值。采样会重新运行独立的临时工程。

按 `Ctrl+F8` [设计用户属性、分组和显示条件](docs/phase14.md)，选中图层后按 `Ctrl+Shift+B` 绑定图层、脚本输入或效果参数。按 `F8` 更改工程属性。原生编辑中，部分开关、数值和颜色可以直接更新，其他修改会重载原生场景。属性默认值保存在 project.json，请用 `Ctrl+Shift+E` 导出完整工程。连续按方向键或接连提交效果参数时，原生编辑会将一组操作合并刷新，等待期间按 `Esc` 放弃这组修改。见[动态编辑实测和边界](docs/phase13.md)。

用「打开」选择 MP4、Video 的 project.json 或项目目录，按编码尺寸创建新场景。用「导入视频」或 Ctrl+Alt+V 追加视频层。已有工程中拖入 MP4 也会追加。Ctrl+L 单层预览可按毫秒取帧，F5 使用原生播放器，Ctrl+Shift+E 导出独立 Scene。见[视频图层和限制](docs/video-layers.md)。

按 `Ctrl+Shift+I` 从手动选择的 Wallpaper Engine 资产库添加粒子、鼠标拖尾、跟随光晕或音频条。选中图层后按 `F7` 打开效果面板。按回车应用参数，在「编辑」模式下自动重载原生画面。点「绘制遮罩」编辑强度和流向。静态画布的预览说明已合并，按 Ctrl+D 查看。详见[阶段 11 实测](docs/phase11.md)、[组件与遮罩操作](docs/authoring.md)和[阶段 10 实测](docs/phase10.md)。

「视图 → 工程投影与相机」可对照保存位置和按工程属性计算的二维坐标，检查相机路径和绑定，也可添加相机。静态视图只识别已核验的比例定位公式。[查看实测与限制](docs/compatibility.md)。

在「播放」菜单选择已运行的 Wallpaper Engine 播放器，打开可信场景，按 `F5` 在画布上预览当前版本。看到「原生交互」后可直接用左键点击或拖动壁纸，无需 `Shift+F5`。在画布上方选「编辑」或在编辑器中按 `F6`，点选图片层拖动，松手刷新，`Ctrl+Z` 撤销。播放器获得焦点后可点工具栏返回编辑器，按 `Esc` 停止播放。静态编辑和导出无需启动播放器。

在「编辑」模式中，拖动四角的方柄等比缩放，拖圆柄旋转。松手刷新原生画面，按 Esc 取消手势。「图层」菜单和图层树右键菜单提供复制、删除、编组、锁定、上移、下移、置顶和置底。在静态画布或原生编辑画布上按住 `Shift` 点击，可从重叠图层中选择。右列说明位置来自原生帧、工程投影、脚本初值还是文档。仅边界的候选可手动选择。脚本位移只用于辅助选取，文档保留原坐标。任意变形或完全遮挡仍可从树中选择。详见[阶段 9 实测](docs/phase9.md)。

**按住右键拖动画布视角**，图层的位置和撤销历史保持不变。滚轮上下平移，`Alt+滚轮` 左右平移，`Ctrl+滚轮` 以指针为中心缩放。编辑时按住 `Ctrl` 依次点击图层来增减选择，按住左键拖动选中层。方向键每次移动 1 个场景像素，按住 `Shift` 每次移动 10 个。多层移动可一次撤销。

在「视图」里打开辅助网格（`Ctrl+G`）或三等分线（`Ctrl+Shift+G`）。拖动时自动标出邻近图层的中心和边缘，可选择吸附。参考线只在编辑时显示。

按 `Ctrl+Shift+E` 导出到新项目目录。打包项目将资源放入 `scene.pkg`，展开项目直接写出 `scene.json` 和各项资源。两种格式都能通过 `project.json` 重开，保留控件和绑定，移除原工坊发布身份。可选封面采用静态合成。

初次使用只解析包内资产。如需外部库，在「资源 → 添加 Wallpaper 资产目录…」手动选择 `wallpaper_engine` 或 `assets`。图层资产面板可查看依赖并提取。编辑态采用静态默认值和系统字体。原生播放时由实际安装的引擎运行脚本、着色器、粒子和音频效果。导出保留对播放器内置资源的引用，不会复制本机安装目录。

- [画布内交互和动态编辑](docs/native-preview.md) · [阶段 8 验收](docs/phase8.md)
- [新建场景、图片导入与原生效果](docs/authoring.md) · [阶段 7 验收](docs/phase7.md)
- [原生预览、交互与取帧](docs/native-preview.md) · [阶段 6 验收与复测](docs/phase6.md) · [31 包实测数据](docs/phase6-validation.json)
- [项目导出、目录结构与重开](docs/export.md)
- [Windows 发行版与播放器实测](docs/release.md) · [31 包导出回归](docs/phase5-validation.json) · [原生窗口实测](docs/phase5-native.json)
- [画布编辑和快捷键](docs/canvas.md) · [阶段 4 验证结果](docs/phase4-validation.json)
- [资产目录、依赖和提取](docs/assets.md) · [逐包统计](docs/asset-validation.json)
- [图形窗口、贴图预览和限制](docs/preview.md)
- [阶段 3 逐包验证结果](docs/phase3-validation.json)
- [场景操作、MCP 配置与 CLI 示例](docs/tools.md)
- [阶段 2 逐包验证结果](docs/phase2-validation.json)
- [命令行用法、目录结构与格式限制](docs/pkg-cli.md)
- [阶段 1 逐包验证结果](docs/phase1-validation.json)
- [开发计划和首版验收标准](goal.md)
- [场景、资源引用和纹理格式](docs/structure.md)
- [按样本编号整理的测试结果](docs/sample-summary.json)

## 构建与测试

以下 PowerShell 命令在项目根目录执行。实测使用 MSYS2 UCRT64、GCC 16.2、Qt 6.12.1、CMake 4.5 和 Ninja。需要 Qt Core、Gui、Widgets、JPEG 插件和 LZ4，默认启用的单元测试还需要 Qt Test。CMake 检测到 Python 3.9+ 时还会加入两种接口的一致性测试。

Windows 原生取帧助手单独使用 MSVC C++20 和 Windows SDK 编译，需要 Python 3.10+、Visual Studio 的 x64 C++ 桌面开发工具及带 C++/WinRT 的 Windows 10/11 SDK。发行目录包含静态链接 VC 运行库的 `wpe-capture.exe`，用户无需开发环境。若只构建静态编辑器，可在配置 CMake 时指定 `-DWPE_NATIVE_CAPTURE=OFF`，并使用新的构建目录。

0.14.1 起另需 C11 编译器。首次配置时，CMake 从 GitHub 下载固定版本的 Tree-sitter 及 JavaScript 语法并核对归档哈希。离线构建可以按 [SceneSyntax.cmake](cmake/SceneSyntax.cmake) 中的提交下载同一归档，分别放在 `build/deps/tree-sitter-0.25.10.tar.gz` 和 `build/deps/tree-sitter-javascript-0.25.0.tar.gz`。发行版不需要网络或 JavaScript 运行时来检查脚本。

推荐使用构建脚本。它只为本次构建设置 UCRT64 路径，检查编译器所需的 DLL，编译并运行一个小程序后再开始并行构建与测试。自定义安装可加 `--prefix D:/msys64/ucrt64`。

```powershell
python -B tools/build_windows.py --probe
$ffmpeg = python -B -c "import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())"
python -B tools/build_windows.py --ffmpeg $ffmpeg
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
cmake --install build/release --prefix dist/wpe-tools
.\dist\wpe-tools\wpe-tools.exe --help
cpack --config build/release/CPackConfig.cmake -B build/packages
```

示例使用本机已安装的 `imageio-ffmpeg` 查找独立 FFmpeg，也可以直接提供独立可执行文件的绝对路径。省略该配置后，使用全新构建目录可生成不含视频取帧后端的版本。[FFmpeg 说明](docs/ffmpeg-notice.md)

Windows 构建会在可执行文件旁复制 DLL。安装目录及 ZIP 中包含 `WPE.exe`、`wpe-tools.exe`、原有的 `wpe-pkg.exe`、Qt 插件、依赖库、说明和许可。测试所需的 `Qt6Test.dll` 留在构建目录。移动工具时请保留整个安装目录。

### 编译器提示缺少 DLL

若 `cc1plus.exe` 提示找不到 `libgmp-10.dll`、`libmpfr-6.dll`、`libmpc-3.dll` 或 `libisl-23.dll`，先运行上面的 `--probe`。直接指定 `g++.exe` 的绝对路径时，位于其他目录的编译器子进程仍需要 UCRT64 的 `bin` 在 PATH 中。独立编译小工具时可以使用 `python -B tools/build_windows.py --gxx -std=c++17 helper.cpp -o helper.exe`，将其余参数传给同一套编译器。

Windows 上使用 MinGW 和 CMake 3.25 及以上时，项目也会为编译、链接和 Qt 自动生成步骤补上编译器目录。已有构建目录需要重新配置一次。构建脚本和 CMake 都只调整进程环境。运行发行版无需安装编译器，也无需修改系统 PATH。

## 验证真实贴图

验证脚本需要 Python、Pillow、PyAV、NumPy 和 LZ4，WPE 自身无需 Python。脚本在两个独立会话中逐项通过 CLI 与 MCP 解码，在内存中比对完整图像的 RGBA 摘要，报告只记录匿名统计。设置 `WPE_TEST_SAMPLES` 后可附加运行真实窗口打开测试。

```powershell
python -B tools/verify_textures.py dist/wpe-tools/wpe-tools.exe 'D:\samples' 'C:/msys64/ucrt64/bin/liblz4.dll' --report build/phase3-report.json
$env:WPE_TEST_SAMPLES = 'D:\samples'
ctest --test-dir build/release -R viewer --output-on-failure
```

## 验证场景文档

用同一批 31 个场景和相邻的 `project.json` 复现实测。测试依赖 Python MCP SDK，运行工具本身无需 Python。脚本使用临时工作目录，分别调用 CLI 和 MCP，独立读取输出包，逐字节核对场景编辑和其余资源，最后按样本编号输出 JSON 汇总。

```powershell
uv run --with mcp==1.18.0 python -B tools/verify_scenes.py 'D:\samples'
```

基准集合使用 [阶段 0 记录](docs/sample-summary.json)的样本顺序和对象 ID。没有这些样本时，可直接运行上面的 CTest，合成测试不依赖工坊资源。

## 验证读写

以下命令分别运行 Windows 目录联接测试和实际样本的往返检查。前者需要 PowerShell 7，后者使用 Python 3.9+ 标准库，按样本逐个在 `build/verification` 下生成并清理临时副本。样本根目录下应包含一个或多个 `scene.pkg`。

```powershell
.\tests\check-junction.ps1 -Executable .\dist\wpe-tools\wpe-pkg.exe
python -B .\tools\verify_samples.py 'D:\samples' --exe .\dist\wpe-tools\wpe-pkg.exe
```

若使用与研究阶段相同的 31 个样本，可追加 `--baseline docs/sample-summary.json` 比对版本、数量、对象 ID 和受影响的索引数量。检查结果以样本编号输出，不含工坊 ID。该脚本会修改测试副本中一个有明确坐标的图片图层，需要样本中存在此类图层。

## 复现阶段 0 的结构研究

研究脚本依赖 Python、Pillow、PyAV 和本机的 liblz4。以下 PowerShell 示例使用 MSYS2 UCRT64 的动态库。将样本目录换成本机路径，目录内应包含相应的 `scene.pkg` 和同目录的 `project.json`。

```powershell
python -B .\tools\probe_structure.py 'D:\samples' --lz4 'C:\msys64\ucrt64\bin\liblz4.dll' --omit-workshop-ids
```

脚本只读输入，在内存中重建包并向标准输出写入统计结果。检查规则来自这批测试样本，遇到未知布局或不符合预期的资源时会停止并报告。仓库不包含壁纸素材。

## 许可

本项目采用 [MIT + NO CLAUDE（MITNC-1.0）](LICENSE)，标识符为 `LicenseRef-MITNC-1.0`。[上游许可模板](https://github.com/the-shop/mitnc/blob/v1.1/versions/MITNC-1.0/LICENSE)。
