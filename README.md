# Wallpaper Custom Editor Qt

WPE 是用 C++ 和 Qt 6 开发的独立 Windows 壁纸编辑器。双击 `WPE.exe`，拖入 `scene.pkg` 即可查看真实贴图合成的静态场景。左侧可切换图层和 TEX，支持图集切帧、内嵌视频定位取帧和 PNG 导出。外观菜单提供工作室和经典两套布局，每套均支持深色、浅色或跟随系统。

## 当前进度

阶段 3 已实现。CLI 和 MCP 共用 26 个工具。在 31 个场景包中，636 个静态 TEX、25 个图集首帧和 25 个视频首帧的原尺寸 RGBA 与参考解码逐字节一致。还核对了所有图集末帧、451 条基础图层资源路径及 31 次静态合成。图形窗口用于查看与导出。修改属性、绑定、撤销、重做及另存可用现有 CLI/MCP。画布直接编辑属于阶段 4，特效、脚本与原生播放器最终画面尚未对照。

- [图形窗口、快捷键、预览示例和限制](docs/preview.md)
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

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
$ffmpeg = python -B -c "import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())"
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64 -DCMAKE_CXX_COMPILER=C:/msys64/ucrt64/bin/g++.exe "-DWPE_FFMPEG:FILEPATH=$ffmpeg"
cmake --build build/release --parallel 4
ctest --test-dir build/release --output-on-failure
cmake --install build/release --prefix dist/wpe-tools
.\dist\wpe-tools\wpe-tools.exe --help
cpack --config build/release/CPackConfig.cmake -B build/packages
```

示例使用本机已安装的 `imageio-ffmpeg` 查找独立 FFmpeg，也可以直接提供独立可执行文件的绝对路径。省略该配置后，使用全新构建目录可生成不含视频取帧后端的版本。[FFmpeg 说明](docs/ffmpeg-notice.md)

Windows 构建会在可执行文件旁复制 DLL。安装目录及 ZIP 中包含 `WPE.exe`、`wpe-tools.exe`、原有的 `wpe-pkg.exe`、Qt 插件、依赖库、说明和许可。测试所需的 `Qt6Test.dll` 留在构建目录。移动工具时请保留整个安装目录。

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
