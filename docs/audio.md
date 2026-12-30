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
