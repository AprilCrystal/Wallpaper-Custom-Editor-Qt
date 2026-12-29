# WPE 0.5.0 · Windows x64 发布与验收

完整解压 `wpe-tools-0.5.0-Windows-AMD64.zip` 后运行 `WPE.exe`。请保留同目录的 DLL、Qt 插件、FFmpeg、说明与许可。按 `Ctrl+O` 打开场景包或已有的 `project.json`。修改图层后，按 `Ctrl+Shift+E` [导出独立项目](export.md)，或用 `Ctrl+S` 单独保存新包。两种操作都要求使用新路径。

## 发行版检查

- 在 Windows 11 上以 Qt 6.12.1、GCC 16.2 构建 Release。CTest 的包、场景、资产、贴图、窗口、工具共 6 组通过。工作室与经典布局均覆盖打包和展开，另检查 100% 与 150% 缩放。高缩放下窗口会随换行增高。
- 本次 ZIP 共 120 个文件，64,797,452 字节。解压后逐文件与安装目录核对一致。SHA-256 为 `801f459632a86aeb9ee04a9f1dfbc4657d8e6f0f9a395c61ac5ffe98838f959e`。重新构建后时间戳等信息可能改变摘要。
- 在子进程中将 PATH 限定为 Windows 系统目录，核对 36 个工具，完成真实包的编辑、两种导出、重开、另存与回包。分别用工作室深色、经典浅色和跟随系统启动 ZIP 内的程序。另在临时副本里加入匹配的 Qt Test 和窗口测试程序，运行原生窗口的编辑及四种导出组合，7 项通过。发行包内无需 Qt Test。
- 用解压后的 `wpe-tools.exe` 重跑[31 包测试](phase5-validation.json)，所得报告与打包前一致。共重开 124 次，核对 62 张封面、2,800 个未编辑资源、2,940 处绑定及 1,505 个控件。逐包核对未编辑时原包字节一致，编辑后独立保存、项目内 PKG 和展开后重新打包三者字节一致。导出保留未保存标记、撤销及重做历史。覆盖、嵌套、格式错误和 MCP 越界写入均被拒绝。

## Wallpaper Engine 实测

使用本机正在运行的 Wallpaper Engine 及安装目录中的原生组件。通过[官方命令行](https://help.wallpaperengine.io/zh/functionality/cli.html)的 `openWallpaper -playInWindow` 载入各份 `project.json`，每次只关闭本轮命名的窗口。没有将项目设置成桌面壁纸，没有上传工坊。WPE 内的画布及封面仍为静态合成。动态表现以原生播放器为准。

[匿名结果](phase5-native.json)按样本号记录，不含原作品、像素或本机路径。独立试放用的项目重新导出到播放器可读的本地目录。S23 试放时右移 720，自动化回归右移 634，其他样本使用相同对象和位移。单独核对这 31 组试放文件，展开版回包与打包版逐字节一致，封面一致，元数据仅标题区分格式。

| 检查 | 观测 |
| --- | --- |
| 首轮完整记录 | 31 份打包项目和 31 份展开项目均打开。62 个窗口采集 249 帧，所有窗口末帧均有明暗或色彩层次 |
| 图层移动对照 | 用发行版为 S09 和 S16 另导出未修改的对照项目，再将图层 16 右移 180 个场景单位。两种格式与对照的画面差为 23.37–23.73，两种已编辑格式之间分别为 1.08 和 0.00 |
| 延长加载 | S23、S24、S25 的取样等待从 1.75 秒改为 5 秒，六个窗口均有画面。S25 仍有较大帧差 |
| 重复打开 S25 | 每种格式各三次，打包版内部帧差为 4.76–18.59，展开版内部为 18.62–29.37，跨格式为 31.26–37.25 |
| S25 的视频时序 | 场景有两份内嵌视频。每种格式连续取 80 帧，首轮按相同序号比较的中位差为 37.60。逐帧到另一段找最接近的画面，两个方向的中位差降到 3.09 和 3.05。重测同序号中位差为 4.78，限定固定偏移时最佳偏移为 0 |

以上数值为 0–255 RGB 通道的平均绝对差，取自缩小后的采样网格。窗口不同时启动，取样时刻不等同于视频时间戳。S25 的两次实测与起播时序影响相符，无法据此断言唯一原因或逐帧一致。对照项目的结果支持原生播放器显示了编辑变化，未逐项核实鼠标响应、音频、粒子或脚本行为。没有以静态封面作为原生动态效果的验收标准。

## 复测

在仓库根目录使用 PowerShell 7。按[构建说明](../README.md)生成带 FFmpeg 的 Release。以下示例假设包和匹配的编译产物位于 `build/release` 与 `build/packages`。使用实际的可信样本路径替换示例，准备 Python 3.10+ 和 Pillow。导出结果和报告请写到新的本地路径。

```powershell
$folder = 'build/smoke/wpe-tools-0.5.0-Windows-AMD64'
Expand-Archive 'build/packages/wpe-tools-0.5.0-Windows-AMD64.zip' 'build/smoke'
python -B tools/verify_release.py $folder --build build/release --input 'D:/samples/example/scene.pkg'
python -B tools/verify_exports.py D:/samples --exe "$folder/wpe-tools.exe" --jobs 3 --retain build/verified --report build/exports.json
```

原生实测单独运行。播放器会执行场景的脚本与特效，请仅使用可信项目。先自行启动 Wallpaper Engine，再明确传入该安装的可执行文件。采集助手需使用支持 Windows.Graphics.Capture 的 Windows、显卡与 Windows SDK，可在 x64 Visual Studio 开发者 PowerShell 中构建。助手不随发行包分发。

```powershell
cl.exe /nologo /std:c++20 /EHsc /O2 /MT /utf-8 tools/player_frame.cpp /Fobuild/player_frame.obj /Febuild/player_frame.exe /link windowsapp.lib user32.lib d3d11.lib
$player = 'D:/path/to/wallpaper_engine/wallpaper64.exe'
python -B tools/verify_player.py build/verified --player $player --helper build/player_frame.exe --delay 1.75 --report build/player.json
python -B tools/verify_player.py build/verified --player $player --helper build/player_frame.exe --samples S25 --delay 2 --series --report build/series.json
```

- 以 `--samples S23 S24 S25 --delay 5` 延长等待，或用 `--samples S25 --delay 3 --repeats 3` 比较独立打开时的帧差。每次指定新的报告文件。
- 移动对照需单独准备一组目录。在 S09 和 S16 下分别用 `project_export` 将未编辑状态导出到 `control`，再执行 `canvas_drag`，参数为 `{"id":16,"dx":180,"dy":0}`。把编辑状态导出到同级的 `packed` 和 `loose`，分别指定同名格式。三次导出保持标题相同且启用封面。以这两组目录的上级作为输入，加 `--samples S09 S16 --delay 3 --compare-control` 运行。
- 测试助手核对窗口名与进程路径，仅采样本次命名窗口。去掉四边各 12.5% 后统计 20 × 12 网格，排除标题栏与边框。报告中 `contrast` 表示末帧各通道空间标准差的平均值，大于 3 记为非纯色。`variation` 比较首末采样，`pairMae` 比较两个窗口的末帧，`coverMae` 仅记录与静态预览的差异。序列比较保留至少 75% 的重叠帧，报告固定偏移下的最小中位差。所有画面统计均在内存中完成。
