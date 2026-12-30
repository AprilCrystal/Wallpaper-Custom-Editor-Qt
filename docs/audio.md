# 0.16.1 原生频谱与响应

## 参考和边界

- [Godot 4.4，audio_effect_spectrum_analyzer.cpp](https://github.com/godotengine/godot/blob/4.4-stable/servers/audio/effects/audio_effect_spectrum_analyzer.cpp) 的 `get_magnitude_for_frequency_range` 把区间聚合与显示分开，区分峰值与均值。参考这一交互，未移植其变换或缓冲区实现。[Godot 项目许可为 MIT](https://github.com/godotengine/godot/blob/4.4-stable/LICENSE.txt)。
- [Audacity 3.6.4，src/FreqWindow.cpp](https://github.com/audacity/audacity/blob/Audacity-3.6.4/src/FreqWindow.cpp) 的 `FrequencyPlotDialog::DrawPlot` 根据分析模式确定坐标范围。WPE 只能直接获得引擎频段，因此按从低到高的索引读数，不推算 Hz 或显示成 dB。[Audacity 的 GPLv3 许可](https://github.com/audacity/audacity/blob/Audacity-3.6.4/LICENSE.txt)未引入本项目。没有复制两者的代码或新增二进制依赖。
- [Wallpaper Engine 的 AudioBuffers](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/AudioBuffers.html) 提供左右声道及平均值。[IEngine.registerAudioBuffers](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/IEngine.html) 使用 16、32 或 64 段。独立探针在脚本全局注册，按一次原生 update 读完整的三组 Float32。保留大于 1 的原始读数。
- [原生粒子发射器](https://docs.wallpaperengine.io/en/scene/particles/component/emitter.html) 有独立的频段与响应范围。即时爆发和持续发射需要分开评估。原生组件及项目资源由用户提供。

## 隔离采样

`native_spectrum` 需要显式 `listen:true`。CLI 传入已运行播放器的绝对路径，MCP 仅接受启动服务时授权的 `--player`。采样时关闭已有预览。生成独立空白工程，只用引擎纯色层及固定脚本并在专用命名窗口采样，不加载用户场景。采样器没有录音、打开麦克风、选择输入设备或调整音量的接口。原生数值可能反映正在播放的其他应用，使用时须征得操作者同意。

```json
{"name":"native_spectrum","arguments":{"listen":true,"bands":32,"samples":30,"intervalMs":50}}
```

只捕获本次命名窗口。用颜色传输会话标识、递增序号、运行时间、频段数、校验值和三个数组。图元中心 3×3 不一致、尺寸改变、校验不符及非法数值均丢弃。分别记录未读出、部分完成和全部完成，帧不足不补零。无信号允许返回真实的零。时间字段 `seconds` 来自引擎，`elapsedMs` 为本次请求的单调时钟毫秒数。间隔是下限，实际速率取决于帧率。请求上限 160 组、计划间隔总时长 20 秒。

## 首轮测量

- 2.8.52 单窗口串行实测。CLI、MCP 各按 16、32、64 段采 12 组，共 72 组，校验拒收 0。未播放校准信号时存在背景活动，因此没有把这批数据标成静音。
- 经操作者许可，另在默认输出播放四段 0.48 秒的低电平单频测试信号，前后各 35 毫秒淡变。只保留频段统计。64 段共 120 组，原生平均值与左右算术平均的最大绝对差为 5.96 × 10⁻⁸。

| 测试频率 | 声道 | 峰值 dBFS | 差值最大频段（从 0 起） | 该段输入侧减另一侧的中位数 |
| --- | --- | --- | --- | --- |
| 148 Hz | 左 | −50 | 6 | 0.1302 |
| 148 Hz | 左 | −38 | 5 | 0.7548 |
| 1250 Hz | 右 | −38 | 34 | 0.9020 |
| 4160 Hz | 左 | −40 | 46 | 1.1068 |

上述频率是已知的输入条件。这一轮验证声道方向、低音电平变化和三种频率的相对次序。两次低音最强频段相差一格，环境中有其他声音。它无法给出通用的频率映射，也无法证明任意音乐和自定义着色器的最终画面一致。

`tools/verify_spectrum.py --listen` 只读原生频谱。`tools/verify_audio_response.py --listen --tones` 会发出测试音，仅在操作者明确同意后使用。两者都需要 `--exe`、`--player`、`--assets` 和独立的 `--report` 输出路径。普通构建与 CTest 不发声。

## 使用音频响应

工作室和经典布局均按 F11。左侧列出当前场景中着色器、脚本和粒子的音频声明，双击定位到相应图层。已声明不等于正在响应，隐藏图层、禁用选项或者指定外部输入的效果需要进一步查看。右侧可选不透明度、亮度和已存在的数值效果参数。按需读取频谱会创建一个独立原生窗口，原有工程内容不会在该窗口执行。

选定频段后可取峰值或均值。增益作用后把信号限制在 0 至 1，再在线性区间内插值。允许两个端点反向。应用后由 Wallpaper Engine 执行生成的 SceneScript。Ctrl+Z 可撤销整次操作。锁定、已有脚本、用户属性、关键帧和输入参数均受保护。修改过生成脚本的正文后，F11 不会擅自接管或移除。需要修改原生脉冲等效果的频段上下限时，在效果面板调整整数对。

```json
{"name":"audio_list","arguments":{"id":1}}
{"name":"audio_bind","arguments":{"id":1,"path":"/alpha","response":{"bands":32,"channel":"stereo","first":0,"last":3,"aggregate":"mean","gain":1.2,"low":0.2,"high":1}}}
{"name":"audio_bind","arguments":{"id":1,"path":"/alpha","response":null}}
```

`audio_list` 可以附加手工选定的 `root`，用来补充包外的引擎资产。写入前可将查询返回的脚本摘要传入 `expectedHash`。低级编辑仍可使用 `effect_update`、`effect_batch` 和 `particle_edit`。两套客户端共享校验及撤销栈。导出时为需要原生频谱的工程保留或启用音频处理。

## 同帧柱高对照

`stereo` 取左右声道算术平均，和被测音频条的矩形模式相同。`average` 保留引擎原样提供的平均值。两者在 16、32 段时确实有差异。F11 的两项独立显示，脚本和监视接口均可取值。

`tools/verify_audio_pixels.py` 制作黑色背景、600 × 300 原生柱形区域、黑灰白电平基准和四排独立参考块。两排用 WPE 生成的透明度映射，另两排用独立脚本直接读取同一组原生缓冲。每次只采集一个命名窗口。重新打开导出包后逐字节核对着色器，检测连续列和生长方向，容差固定为 2 物理像素。读数先按 8 位颜色量化，柱高还需按整数像素取样。

| 2.8.52 测试组 | 帧数 | 柱高比较 | 左右均值最大偏差 | 引擎平均偏差超过 2 像素 |
| --- | ---: | ---: | ---: | ---: |
| 安装目录兼容模板，16、32、64 段，上下两种方向 | 288 | 10,752 | 1.118 px | 335 |
| 样本中 6 对已核对摘要的着色器，16 段，从底部向上 | 288 | 4,608 | 1.118 px | 349 |

CLI 与 MCP 各导出的同设置测试包逐字节相同。两种绑定和各自的独立脚本比较，30,720 次取样均未出现颜色差异。第一组引擎平均的超差为 16 段 113 次、32 段 222 次、64 段 0 次。第二组通过 `--source` 只取已核对的顶点和片元文件，保留引擎合成层，使用内部音频源和普通直柱。没有加载工坊工程中的其他脚本或发布其素材。圆形、圆角、空心、分段、外部输入、原作者所有组合参数以及不同 Windows 输出设备均不在此结论内。

## 脉冲与粒子原生复验

- `tools/verify_particle_audio.py` 使用独立 720 × 480 黑底工程。6 组相邻的双频段区间，每组放置一枚未调制红色发射器、三个受控发射器、三枚官方 Pulse 效果和三个 SceneScript 脚本色块。额外放置绿色定位标记。CLI 与 MCP 构造、导出并重开，最终场景包一致。普通调用仅做离线检查。原生采样需要 `--player --listen`，主动测试音还需显式 `--tones` 和操作者许可。
- 初次 0.1 秒短寿命方案重复测试时，几次未能显示常亮对照，检测程序在播放测试音前中止。换成显式控制点 1、0.28 秒寿命和连续三次就绪检查后采到了有效对照。两项设置一同改变，不能据此判定某一项是根因。
- 经确认播放 4160 Hz、−40 dBFS、0.55 秒左、右和双声道短测试音各一次，背景也有活动。检查 87 帧，每帧六个常亮对照均为 255。在 Pulse 透明度模式中，把同帧量到的 16 段双频段均值按 0 到 1 平滑插值，与官方效果亮度对照。共 1,566 对，最大绝对误差 1.25 个 8 位灰阶。
- 球形发射器速率 80、上下限 0.54 和 0.8。以同帧参考值筛选最近两个高于 204/255 的连续测点，低信号则需连续至少 0.31 秒不超过 65/255。取最近 0.43 秒、最少五帧，间隔大于 120 ms 的窗口跳过。强信号 98 个采样点全部有粒子，安静区间 129 个采样点均已消退。该规则在观察数据后制定，用于检查极端区间，不是独立的统计预测。
- 主动信号与其他播放叠加，不能把安静的频段视为系统全静音。上述试验验证开关响应及 Pulse 的声道计算，不推断粒子精确出生次数、临界时刻或瞬发粒子行为。普通 CTest 没有声音输出。

## 编辑与界面验收

- `tools/verify_audio.py` 对 31 个 Scene 做独立 CLI/MCP 对照。34 枚音频条中 19 个条数不是整数。62 对仅差尾部空格的参数键保持独立。236 处原生音频开关中 85 处已配置。修改 176 个图层，检查 9 个锁定图层、142 组频段保护及 30 个可用透明度目标。执行撤销重做，导出和重新打开，2,800 份原资源未变。
- 工作室深色和经典浅色 F11 的实际窗口反馈均为「通过，保留这版」。每种布局实读 100 组原生频谱，测试反向框选、筛选、应用、取消、撤销重做和解除绑定。新增的声道区分沿用原控件位置。
- Ctrl+F10 发射器声道、上下限及起止频段实窗另行评审，反馈为「通过，保留这版」。同一设置在两种布局都能重新打开，并已验证还原、取消、撤销与重做。

## 独立发行版

- `dist/wpe-tools-0.16.1-Windows-AMD64/WPE.exe` 直接运行。ZIP 的 SHA-256 为 `40775da3d11f92a6f9cca309f91d3c29206f41947542fdd7f081124c0cb9dab9`。
- 9 组 CTest 通过。独立目录有 5 个 EXE、32 个 DLL。干净 PATH 验证 123 个工具、编辑、导出、重开及三种主题启动。Qt 发行环境 27 项通过。
- 发行目录重新运行音频和粒子保护回归，31 个场景通过。686 个 TEX 的像素和 25 个内嵌视频末帧均与参考解码吻合。15 个独立 Video 工程转换和重开通过。原生测量与上述文件回归分开进行。

## 0.20.0 · 原生外部纹理与圆形音频条

### 设计依据

本轮仅参考上游实现和交互，没有将其源码、二进制或示例素材引入发行包。

| 资料 | 许可 | 用于本轮的判断 |
| --- | --- | --- |
| [CAVA · orion_circle.frag](https://github.com/karlstav/cava/blob/b193611252eb6a8d5a74eb5b227ec61ecce973a6/output/shaders/orion_circle.frag#L36-L100) 和 [sdl_glsl.c](https://github.com/karlstav/cava/blob/b193611252eb6a8d5a74eb5b227ec61ecce973a6/output/sdl_glsl.c#L193-L232) | [MIT](https://github.com/karlstav/cava/blob/b193611252eb6a8d5a74eb5b227ec61ecce973a6/LICENSE) | 将半径、角度、条间距分开检验。只对已经由 Wallpaper Engine 画出的像素采样，分别核对内外圆、非正方形画布和角度接缝。 |
| [Godot 4.4 · ShaderMaterial](https://github.com/godotengine/godot/blob/4.4-stable/scene/resources/material.cpp#L241-L470) 和 [资源选择器](https://github.com/godotengine/godot/blob/4.4-stable/editor/editor_properties.cpp#L3239-L3268) | [MIT](https://github.com/godotengine/godot/blob/4.4-stable/LICENSE.txt) | 先识别着色器公开的参数及类型，再显示相应的资源选择。材质默认值、实例覆盖和解除覆盖分开处理。 |
| [Wallpaper Engine 变量和采样器](https://docs.wallpaperengine.io/en/scene/shader/variables.html) | 官方格式文档 | 频谱数组、纹理编号、选项开关和额外采样器是不同机制。着色器声明只证明能读某项输入，不能单凭声明判定正在使用。 |

31 个包中的六对音频条着色器里，仅一对明确声明了 `externalAudioBuffer`、纹理槽 1、`HasExternalAudioBuffer` 与 `SOURCE` 的关系。S23 图层 571 的实例请求外部输入，实例和材质均未提供该槽的纹理。保留原始设置并揭示缺少绑定，不改写作者的其他选项。只从用户提供的样本中临时读取已核对的着色器对，不随代码发布。

### 使用与限制

选中图层，按 F7，选择效果及通道。在支持的增强版音频条中，“频谱来源”可以选工程 TEX 或引擎频谱。“导入”把 PNG、BMP 或 JPEG 读成 RGBA 数据并放入工程，不会另建可见图层。推荐无损 PNG，透明像素的 RGB 也可能参与计算。“查看”在 TEX 侧栏打开槽 1 的数据。“清除”撤销这个实例的覆盖并返回引擎频谱，保留素材和材质默认值。想暂时停用覆盖，直接选“引擎频谱”。用 Ctrl+Z 和 Ctrl+Y 可撤销重做。F11 区分未绑定、未定位、引擎频谱和外部纹理。

普通内置音频条没有外部采样器。播放器提供的渲染目标、效果通道间连线和动态绑定继续只读。没有将纹理视为系统音频设备。实际是否读入以原生渲染为准。勾选外部模式时若找不到已有数据，请明确选择一项来源。带有未绑定选项的原工程仍可按原状打开、编辑其他参数和导出。单独的 `HasExternalAudioBuffer` 不足以判断是否使用数据，原生试验中显式设为 0、1 和未写出都能读取已连接的槽 1。

工作室深色、经典浅色两张 F7 频谱来源实窗已经展示。用户对来源、导入、查看及清除的布局反馈为「通过，保留这版」。

### 复核方法

- 在当前 31 个样本中，34 个音频条里 11 个有这种输入声明，10 个默认走引擎。S24 的 118 和 232 均为正常的引擎输入。S23 的 571 是唯一选择了外部来源却未赋值的实例。离线试验在副本上为全部 11 个逐一接入现有 TEX，比较 CLI 和 MCP、拒绝未赋值启用、撤销重做并打包重开。保留 2,800 个原资源。没有把工坊场景交给原生播放器。
- 安静环境下，`verify_spectrum.py` 对 16、32、64 段分别用 CLI 和 MCP 采 12 组，72 组的左、右和引擎平均数组都为零，校验拒收 0。随后 `verify_audio_pixels.py --expect-silence` 用安装目录的着色器测试向上和向下两种排列，12 组各 20 帧。黑灰白校准块均为 0、127、255。240 帧的 600 × 300 柱区完整全黑，8,960 个柱位和四排脚本参考读数均为零。没有操作系统音量或录音。这证明采样时段的引擎读数和输出，不能推断其他应用始终无声。
- `verify_audio_inputs.py` 用已核对的原始着色器对、均匀四通道值、逐通道孤立值和全零输入生成独立工程。对照组用常规图层导入、隐藏图层，在展开的工程副本中写入已索引的纹理路径，省略辅助开关。试验组用新命令直接导入并打包重开。逐帧核对 WGC 与 PNG，要求稳态全帧 RGB 与对照组相同，CLI 与 MCP 输出的包和画面也要一致。仅用 Python 评估已渲染像素，没有将计算结果送入预览。
- 直条高度由每个像素四通道算术平均值校准。内外圆按 600 × 300 的椭圆取样，报告与理想连续几何有差异的全部像素，以及其中跨两个扇区的 2 × 2 像素组和几何边缘的数量。外圆关闭下限裁切后，椭圆外的像素仍可能发亮，即使输入为零。显式启用“裁去低值”可裁切。16 段试验中椭圆外从 34,012 个亮点变为 0。64 段四通道初测，内圆与理想边界差 86 像素，外圆关闭和开启裁切分别差 99 和 95。对应 96 帧全部通过原生对照。未断言任意显卡与理想方程逐像素一致。
- 原生测量按单窗口串行执行。路径必须由操作者选择。下例的 `$cli` 指向解压版的 `wpe-tools.exe`，`$player` 指向同一台电脑上已经在运行的播放器。只有获得读取原生频段数值的许可时才运行带 `--listen` 的命令。最后一项额外需要 NumPy。

```powershell
python -B tools/verify_audio.py --exe $cli --assets $assets --source $samples --report build/audio.json
python -B tools/verify_spectrum.py --exe $cli --assets $assets --player $player --listen --report build/spectrum.json
python -B tools/verify_audio_pixels.py --exe $cli --assets $assets --player $player --listen --expect-silence --report build/quiet.json
python -B tools/verify_audio_inputs.py --exe $cli --assets $assets --source $samples --player $player --report build/inputs.json
```

### 0.20.0 发行复验

独立解压版逐组对照了 16、32、64 段、三类纹理和四种排列及裁切组合。每组分别运行工具绑定及独立接线的原生工程，各取 8 个稳定帧。两个协议共 72 组、1,152 帧，所有组的稳态 RGB 与原生对照相同，两种协议导出的包和 RGB 也逐组相同。5,376 根直条的最大高度误差为 0.471 像素。内外圆与理想连续曲线每帧最多差 99 个像素，均位于边缘或跨扇区的 2 × 2 像素组内。结论限于这组输入、着色器、输出分辨率和本机播放器。

Windows x64 独立目录为 `wpe-tools-0.20.0-Windows-AMD64`，ZIP 69,715,721 字节，SHA-256 为 `F8B5C3D643C4DEC193777DC3DA07858ED0EFBF3B84364073E8DDD69F3E22294D`。13 组 CTest 通过。清空开发工具路径后，检查了 142 个文件中的 5 个程序、33 个 DLL、166 项工具和 55 项 Qt 测试。独立目录重跑 31 个场景的音频编辑、外部输入、恢复和资源校验，保留 2,800 个现有资源。686 个 TEX 首帧、25 个内嵌视频末帧、15 个视频直编和转场景、一个真实 Web 工程的离线检查均已通过。没有在本机以外的 Windows 系统上运行。
