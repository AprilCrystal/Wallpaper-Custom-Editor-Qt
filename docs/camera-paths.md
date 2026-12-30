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

## 编辑相机路径

在图层树中选中相机，按 `Ctrl+Shift+F10` 或使用“视图 → 相机路径”。未选中相机时优先打开最后一个可见相机。相机全部隐藏时显示最后一个相机。工程还没有相机时，点“新建”添加片段，应用时同时创建相机。取消不会改动工程。

- 左侧可选择依次播放或随机播放，新建、复制、上移、下移或移除片段。右侧可以取消“参与播放”，停用的片段仍保留。更改长度会按比例重排帧号。若多个点移到同一帧，或片段带有事件，拒绝改动。
- 选中一行后，滑块可以单独移动到目标帧。“移至当前帧”移动选中行，“删除所选帧”只删选中行。目标已有同轴关键帧时不覆盖。每条曲线至少保留一个点。
- 直接编辑 X、Y 或缩放会在当前帧写入对应通道。表中的横线代表该轴在这里没有点。“补齐关键帧”只给缺少的轴填入当前曲线值。改变插值只作用于该帧已有的点。对原有自定义手柄或各轴插值不同的点，保留原设置直到用户明确更改。
- 窗口内可以撤销和重做。应用整批修改后，主窗口的一次撤销会恢复原图层及资源。画面上的真实取景受脚本、队列和其他相机影响。滑块读取曲线，不运行 SceneScript。按 F5 在原生播放器检查。
- 支持默认二维正交相机。路径使用绝对坐标，视点与目标的 XY 曲线一致。旧式时间戳、独立目标曲线、带父级的相机、被绑定的队列或路径引用及无法识别的格式按只读处理。项目内路径优先，外部资产仅按用户指定的目录读取。修改写入新的相对路径，不改原始字节，避免破坏其他相机共用的文件。

## 工具回归

`tools/verify_camera_edits.py` 用 CLI 和 MCP 在 31 份工程副本上创建片段、复制、停用、重排时间、按轴加点和采样，验证失效版本、越界、撤销重做、存包及重开。11 个现有相机的位置脚本、缩放绑定和原文件保留，其余 20 个工程新建相机。31 份输出逐对相同，2,800 个原有资源内容不变。另用 S01 和 S24 对照展开工程，核对两端新增的 JSON。两套界面在深色、浅色和跟随系统下均通过，实窗用户反馈「通过，保留这版」。

## 从文档工具到原生播放器

本轮用 `camera_path_edit` 直接创建相机和关键帧，依次验证草稿、采样、撤销、重做、展开清单、压包重开和原生播放。固定与队列用 CLI，运动与循环用 MCP，始终串行。构建版有 12 个定点观测，标记的中心与尺寸误差为零。71 对运动标记的最大单轴反推偏差 0.455 px。顺序队列的 72 次观测依次出现 −20、20、−20、20，中间隐藏片段未显示。循环测试故意在末尾添加一个 Y 位置不同的单次片段，72 次观测中原片段的两端依次出现 1、1.5、1、1.5、1 倍，没有进入下一个片段。原生时间与 WGC 抓取时刻不锁帧。这些数据只针对受测片段。

S24 原始默认相机 1297271 的位置存档约为 (2434.38, 725.25)，实际使用 x3 和 y1 默认值 0、0，倍率取 newproperty30 的 1。测试先检查原位置脚本与已审查摘要一致，在自建红绿标记工程上使用相同脚本、绑定名及数值。原生默认标记为 (240, 180)、(400, 180)。随后用工具加路径，保留脚本及缩放绑定，打包重开。标记分别到 (152, 204)、(392, 204)，宽高为 36，与独立无绑定的定点对照相同。另测五组父层、子层和相机偏移缩放，静态投影与原生标记边界的差异不超过 1 像素。原工程路径为空，没有把这个实验当作真实工坊非空路径的覆盖证据。

四个受控用例通过 `tools/verify_serial.ps1` 的 pathsFixed、pathsMotion、pathsQueue、pathsLoop 运行，projection 用例另外传入 `-Source` 指向只读样本目录。离线命令 `python -B tools/verify_camera_edits.py --exe $cli --assets $assets --source $samples --report build/check-paths.json` 需要一个未占用的报告路径。
