# 0.20.3 相机路径与工程投影

## 格式研究

- 31 个本地 Scene 里，S17、18、19、23、24、25、26、27、29、30、31 都引用 scripts 下的相机路径。它们的 `paths` 全为空数组。S24 的 1297271 是二维默认相机，位置由脚本控制，缩放绑定了用户属性。空数组表示没有可播放的路径，不能归类为缺失文件，也不能据此推断非空路径格式。
- [Wallpaper Engine 相机设置](https://docs.wallpaperengine.io/en/scene/models/camera.html)、[ICamera](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/ICamera.html) 与 [ICameraPath](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/ICameraPath.html) 说明可见相机优先级、顺序或随机队列、二维缩放、三维视场角以及路径在运行时的帧位置。这些文档描述操作和接口，没有给出完整的项目 JSON 规范。
- [Godot 4.4 Camera2D](https://github.com/godotengine/godot/blob/4.4-stable/scene/2d/camera_2d.cpp) 的 `get_camera_transform` 和 [PathFollow2D](https://github.com/godotengine/godot/blob/4.4-stable/scene/2d/path_2d.cpp) 的位置取样，MIT。沿用场景坐标、预览时间与持久化姿态分离的做法。WPE 的时间单位按帧，继续使用已有曲线求值器。
- [webwallgl 的相机回归](https://github.com/oneincase/webwallgl/blob/98793987209b44c1d02e7cd3ccf7e13e3795c469/scripts/verify-camera.mjs#L623-L640) 和[相机路径模块](https://github.com/oneincase/webwallgl/blob/98793987209b44c1d02e7cd3ccf7e13e3795c469/renderer/vendor/we-scene/render/camera-path.js)，仓库根许可证为 MIT。参考其区分分量通道和标量通道、队列与片段的测试方式。原生播放器仍是正式预览来源。
- [linux-wallpaperengine 的 CameraPath 测试](https://github.com/aniuzhong/linux-wallpaperengine/blob/6d7ae05bce89373ef148bb4d40e7a01fca02b4b4/src/WallpaperEngine/Testing/Cases/CameraPath.cpp#L66-L105) 和[结构调查](https://github.com/AzPepoze/linux-wallpaperengine/blob/ab03ff27c7af8d62a470259da9ee96cda5e39bf9/docs/dev/scene-schema.md)，两仓库根许可均为 GPLv3。用于核对传统时间戳变换与现代逐轴曲线的差异、`options`、`zoom`、`eye`、`center` 和 `up` 的数据形状。没有引入第三方实现、样本或依赖。
- 早先的空路径测试只在临时目录写入 JSON，没有更新 WPE 的 `wpe-package.json`。该文件不会随清单导出，不能证明路径已读取。本次在文件清单登记相机路径，展开与打包重开分别检查。

## 受控实验

用临时 640 × 360 场景在 (240, 180) 和 (400, 180) 放置两个 24 × 24 的纯色标记。相机基础偏移为零、缩放为 1。外部路径设置偏移 (32, 16)、缩放 1.5、30 fps、120 帧。先用 0.20.2 解压版导出重开，再由已经运行的本机播放器读取。原生窗口首尾标记中心实测为 (152, 204) 与 (392, 204)，宽高均为 36 像素。对应屏幕左上角为原点、Y 轴向下的二维投影。常值测试只证明该组合改变了原生画面，连续关键帧与队列另测。

使用同一暂存和重开流程另建两组无脚本控制图，分别串行验证。

- 运动路径先停在 (−24, −16) 与 1 倍缩放，帧 30 至 90 同步移动到 (24, 16) 与 1.5 倍，120 帧结束。71 对标记取样中有 29 个两位小数可辨的中间倍率。根据投影间距反推缩放，再按线性关系核对相机中心，最大单轴差 0.455 px，块尺寸误差最大 0.875 px。这个试验验证空间关系，不把异步捕获时间等同于精确原生帧号。
- 顺序队列用三个 45 帧的片段，X 偏移 −20、0、20，中间片段隐藏。71 对观测中读到的变化序列是 −20、20、−20、20，未观察到停留在隐藏片段。没有据此推定随机模式的分布。
- 复现时先关闭专用探针，使用 `tools/verify_serial.ps1` 的 `camera`、`cameraMotion`、`cameraQueue` 三项，参数与[字体测试](fonts.md)相同。每轮使用独立的新报告路径。
