# Wallpaper Custom Editor Qt

WPE 是用 C++ 和 Qt 6 开发的独立 Windows 壁纸编辑器项目。当前提供 `scene.pkg` 读写库和命令行工具。首版图形编辑器将支持真实贴图预览和画布编辑。

## 当前进度

阶段 1 已完成。Qt 命令行工具在 31 个本地场景包上实际解出 2,831 个条目。所有原样回包与源包逐字节相同。逐包修改一个图层的位置后，Qt 和独立的 Python 解析器均能重开新包，其余 2,800 个条目的内容保持一致。原生播放器兼容性尚待验证。

- [命令行用法、目录结构与格式限制](docs/pkg-cli.md)
- [阶段 1 逐包验证结果](docs/phase1-validation.json)
- [开发计划和首版验收标准](goal.md)
- [场景、资源引用和纹理格式](docs/structure.md)
- [按样本编号整理的测试结果](docs/sample-summary.json)

## 构建与测试

以下 PowerShell 命令在项目根目录执行。实测使用 MSYS2 UCRT64、GCC 16.2、Qt 6.12.1、CMake 4.5 和 Ninja。需要 Qt Core，默认启用的单元测试还需要 Qt Test。

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64 -DCMAKE_CXX_COMPILER=C:/msys64/ucrt64/bin/g++.exe
cmake --build build/release --parallel 4
ctest --test-dir build/release --output-on-failure
cmake --install build/release --prefix dist/wpe-pkg
.\dist\wpe-pkg\wpe-pkg.exe --help
cpack --config build/release/CPackConfig.cmake -B build/packages
```

Windows 构建会在可执行文件旁复制 DLL。测试目录含 `Qt6Test.dll`，安装和 ZIP 仅打包命令行工具及其运行依赖。移动工具时请保留整个安装目录。

## 验证读写

以下命令分别运行 Windows 目录联接测试和实际样本的往返检查。前者需要 PowerShell 7，后者使用 Python 3.9+ 标准库，按样本逐个在 `build/verification` 下生成并清理临时副本。样本根目录下应包含一个或多个 `scene.pkg`。

```powershell
.\tests\check-junction.ps1 -Executable .\dist\wpe-pkg\wpe-pkg.exe
python -B .\tools\verify_samples.py 'D:\samples'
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
