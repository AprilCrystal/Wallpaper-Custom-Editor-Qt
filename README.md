# Wallpaper Custom Editor Qt

WPE 是面向 Windows 的独立壁纸编辑器项目，计划用 C++ 和 Qt 6 实现。首版将支持打开 Wallpaper Engine 的 `scene.pkg`、解包、预览真实贴图、在画布上编辑图层，以及重新打包。

## 当前进度

已完成文件结构研究。31 个本地场景包都通过了原样回包的逐字节比对，以及单个图层位置修改后的重读测试。当前仓库提供研究工具和结果，Qt 编辑器与可运行的 EXE 尚在计划中。修改包还需要在原生播放器中验证。

- [开发计划和首版验收标准](goal.md)
- [场景、资源引用和纹理格式](docs/structure.md)
- [按样本编号整理的测试结果](docs/sample-summary.json)

## 复现检查

研究脚本依赖 Python、Pillow、PyAV 和本机的 liblz4。以下 PowerShell 示例使用 MSYS2 UCRT64 的动态库。将样本目录换成本机路径，目录内应包含相应的 `scene.pkg` 和同目录的 `project.json`。

```powershell
python -B .\tools\probe_structure.py 'D:\samples' --lz4 'C:\msys64\ucrt64\bin\liblz4.dll' --omit-workshop-ids
```

脚本只读输入，在内存中重建包并向标准输出写入统计结果。检查规则来自这批测试样本，遇到未知布局或不符合预期的资源时会停止并报告。仓库不包含壁纸素材。

## 许可

本项目采用 [MIT + NO CLAUDE（MITNC-1.0）](LICENSE)，标识符为 `LicenseRef-MITNC-1.0`。[上游许可模板](https://github.com/the-shop/mitnc/blob/v1.1/versions/MITNC-1.0/LICENSE)。
