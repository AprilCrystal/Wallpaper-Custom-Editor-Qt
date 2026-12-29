# WPE 0.7.0 · 从零创作验收

[使用说明](authoring.md) · [工具接口](tools.md) · [31 包记录](phase7-validation.json) · [原生测量](phase7-native.json)

运行环境为 Windows 11 x64、Qt 6.12.1、GCC 16.2、Wallpaper Engine 2.8.52。验证分为已有场景的增量编辑，以及自建场景的导出和原生播放。

## 已有场景和空白项目

- 两个独立进程分别使用 CLI session 和 MCP stdio。对 31 个场景逐一添加相同的本地 PNG 和原生滚动效果，验证参数、撤销两步、重做两步、另存新包及重开。每次比较两端结果。31 对新包完全相同，原来 2,800 项非场景资源逐字节相同。原图层及其他场景字段按 JSON 值比较。另有测试覆盖原始 BOM、换行、数字拼写和字段顺序。
- 从无输入包的新文档开始，使用 Qt 测试中绘制的 1280 × 720 暮色湖湾图。图像导入、重做、重开后解码的 RGBA 摘要均与 PNG 相同。用新建标题分别导出打包与展开工程。滚动效果的定义、材质、顶点和片元程序均按源字节核对。此项验证不向仓库上传素材。
- 两个工具入口均能列出、添加并撤销本机符合约束的 14 个模板。对照实测选用滚动效果。其他 13 项验证了模板读取和文档操作，未逐项检查原生动态画面。没有对 31 个修改后的样本逐一启动播放器。
- Qt 单测覆盖透明像素、JPEG 和 BMP、同名多图、非整齐尺寸、错误输入、资源同名冲突、链接、撤销后分叉及保存重开。两套实窗均验证创建、导入、选择、撤销、重做、模板搜索、参数写入和保存。用户已确认保留深色工作室画布和浅色经典布局的效果窗口。

## 原生播放

直接将便携版导出的 `project.json` 交给运行中的原生播放器，使用独立命名窗口，每组采集 4 帧。另用编辑器的原生预览接口重开工程，各采集 6 帧 1280 × 720 的客户区 PNG。校验 WGC 数据与 Qt 输入一致，核对 PNG 解码后的 RGBA 摘要。实测结束关闭各自的测试窗口。

| 工程 | 直接播放的首尾变化 | 预览接口 | 实测水平速度（画幅/秒） | 每帧 RGB 平均绝对误差的最大值 |
| --- | ---: | --- | ---: | ---: |
| 无效果打包对照 | 0 | CLI | 0 | 0.1430 |
| 滚动效果打包项目 | 4.68 | CLI | −0.0901 | 0.3718 |
| 滚动效果展开项目 | 4.49 | MCP | −0.0895 | 0.4477 |

直接播放的变化值来自窗口中央 20 × 12 分区的 RGB 均值。客户区逐帧分析使用原图做水平循环相关，测得图案位移及时间，再按位移对齐后比较 0 到 255 范围内的 RGB。静止对照不做位移修正。原生滚动模板对速度幅值取平方，水平参数 0.3、垂直参数 0、平铺 1 × 1 对应图案每秒向左移动 0.09 个画幅。速度容差为 0.012，单帧平均绝对误差上限为 5。独立播放的起始相位可以不同。

工作室深色和经典浅色实窗分别重开打包场景，验证同一原生帧、Qt 控件与 PNG 的 RGB，缩小、恢复原窗口并确认对齐，停止预览后回到原来的画布缩放和编辑状态。预览继续使用阶段 6 的交互约定。

### 一次失败与修正

首次用无效果对照工程试放时，播放器发生 0xC0000005 访问冲突。恢复播放器后复核发现，原测试项目写出了空的 `general`，而 31 份样本都带有控件表。在包与封面字节完全不变的情况下，仅在项目描述中补上空的 `general.properties`，对照工程通过，之后两种导出也通过。没有解析崩溃转储，尚不能判定播放器内部的唯一原因。新建、独立 PKG 重开、原生临时快照与项目导出现在都保证写出控件表。已有非对象类型的异常控件表会阻止导出。

## 发行版

- Windows AMD64 ZIP 共 123 个文件，65,151,192 字节。解压后与安装目录逐文件一致。SHA-256 为 `c754c548c6d6b4182b95166b62751d3ac11975510ed99ef4d748f9b1efb77e09`。
- CTest 六组通过。仅有 Windows 系统目录的 PATH 下完成 45 个工具的集成测试，以及工作室深色、经典浅色和跟随系统启动检查。临时副本加入匹配的 Qt Test 后，窗口测试 11 项通过。发行包无需 Qt Test。
- 构建目录首次链接前放置 LZ4 运行库。直接从构建目录试用时应等待构建和运行库部署全部完成。用解压后的工具重跑 31 包，报告与打包前一致。

## 复现

先按仓库说明完成 Release 构建，用带 x64 MSVC 和 Windows SDK 的开发者终端编译 [player_frame.cpp](../tools/player_frame.cpp)。需要 Python、Pillow、NumPy、同一批样本及手动指定的真实资产库。使用新的输出目录。原生测试只对可信的自建工程运行，须先启动对应播放器，并避免其他测试同时控制播放器。

```powershell
$assets = 'D:/path/to/wallpaper_engine/assets'
$player = 'D:/path/to/wallpaper_engine/wallpaper64.exe'
$env:WPE_TEST_ASSETS = $assets
$env:WPE_TEST_CAPTURES = "$PWD/build/authoring-ui"
.\build\release\tst_viewer.exe -platform windows authoring
$tool = 'dist/wpe-tools/wpe-tools.exe'
$image = "$env:WPE_TEST_CAPTURES/landscape.png"
python -B tools/verify_authoring.py --exe $tool --samples D:/samples --assets $assets --image $image --output build/new-test
cl.exe /nologo /std:c++20 /EHsc /O2 /MT /utf-8 tools/player_frame.cpp /Fobuild/player_frame.obj /Febuild/player_frame.exe /link windowsapp.lib user32.lib d3d11.lib
python -B tools/verify_authoring_player.py --exe $tool --player $player --helper build/player_frame.exe --image $image --work build/new-test
$env:WPE_TEST_PLAYER = $player
$env:WPE_TEST_NATIVE_INPUT = "$PWD/build/new-test/cli/packed/scene.pkg"
.\build\release\tst_viewer.exe -platform windows nativePreview
```
