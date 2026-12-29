# WPE 0.4 · 真实贴图和静态预览

完整解压 Windows 便携包，双击 `WPE.exe`，按 `Ctrl+O` 打开场景包，也可以把文件拖入窗口。命令行可直接运行 `WPE.exe "D:\samples\scene.pkg"`。

**外观菜单**分别设置布局和主题。首次使用默认工作室深色，采用石墨灰界面和钢蓝选中行。工作室在宽窗口显示右侧属性，经典使用紧凑列表和工具栏。每种布局都能切换深色、浅色或跟随系统。手动选择保存在当前用户的 Qt 设置中，切换时保留文档、选中项和手动缩放。系统模式订阅 Qt 的配色方案变化通知。窗口无法取得系统偏好时采用深色。

```powershell
.\WPE.exe --layout studio --theme system "D:\samples\scene.pkg"
.\WPE.exe --layout classic --theme light "D:\samples\scene.pkg"
```

命令行选项只指定本次启动方式。调整布局和主题不影响场景像素或 PNG 导出。布局参考 [Disc Image Studio 设计页](https://github.com/JiaFeiMiao-K-Cat/DiscImageStudio/blob/main/docs/images/ui-design.png) 的图层、画布及属性分区，以及 [Krita 工作区](https://docs.krita.org/en/user_manual/getting_started/navigation.html)与 [Kdenlive 界面](https://docs.kdenlive.org/en/user_interface.html)的侧栏和缩放工具。界面代码与图标使用 Qt Widgets 和 QPainter 实现。

## 工作区

- 打开后先显示整张场景。拖动左栏边界调整宽度，单击图层在[画布上编辑](canvas.md)，双击或按 `Ctrl+L` 查看变换前的基础图像，切到 TEX 查看包内贴图。搜索覆盖图层名、ID 或贴图路径。点击“整张场景”恢复合成。
- 图集默认取第 0 帧，视频默认取开头。选中后在工具栏输入帧号或毫秒数。棋盘格表示透明区域。下方的诊断会列出未模拟的特效、特殊图层或缺失资源。
- 按住右键拖动平移视角，滚轮上下平移，`Alt+滚轮` 左右平移，`Ctrl+滚轮` 以鼠标所在位置为中心缩放。底部滑块调整缩放比例。“1:1”按屏幕物理像素显示。选择“导出 PNG”保存当前预览的原尺寸图像，不含背景棋盘和界面。目标文件必须是新文件。
- 展开左下角的缓存设置，可调整预算或清空。静态合成使用可见图层的实际像素，缩略图复用这次解码。切换到其他 TEX 才读取相应页面。视频通过程序目录中的独立 FFmpeg 进程取一帧，使用临时目录，不播放声音。

| 快捷键 | 操作 |
| --- | --- |
| Ctrl+O / Ctrl+Shift+S | 打开场景包 / 导出 PNG |
| Ctrl+1 / Ctrl+2 / Ctrl+3 | 整张场景 / 浏览图层 / 浏览 TEX |
| Ctrl+B / Ctrl+F | 切换侧栏 / 查找 |
| Ctrl+Alt+I | 显示或收起预览属性 |
| Ctrl+0 / Ctrl+9 | 适应窗口 / 实际像素 |
| Ctrl++ / Ctrl+- | 放大 / 缩小 |
| Ctrl+D / Esc | 切换诊断 / 收起诊断、缓存或清除搜索 |

## CLI 和 MCP

两个入口使用[同一份工具清单](tools.md)。预览操作共享同一个 Qt 渲染器，自动化会话与图形窗口各有独立的当前文档。下面的 PowerShell 7 示例读取首个 TEX 并输出场景预览。请先选择一个不存在的输出文件。

```powershell
$pkg = 'D:\samples\scene.pkg'
$tool = '.\wpe-tools.exe'
$list = & $tool --open $pkg tex_list | ConvertFrom-Json
$entry = $list.entries[0].entry
$calls = @(
    @{ name = 'scene_open'; arguments = @{ input = $pkg } }
    @{ name = 'cache_set'; arguments = @{ limitMiB = 128 } }
    @{ name = 'tex_info'; arguments = @{ entry = $entry } }
    @{ name = 'tex_preview'; arguments = @{ entry = $entry; maxEdge = 0; metadataOnly = $true } }
    @{ name = 'scene_preview'; arguments = @{ maxEdge = 1600; output = (Join-Path $HOME 'wpe-preview.png') } }
    @{ name = 'ui_preview'; arguments = @{ layout = 'studio'; theme = 'system'; metadataOnly = $true } }
    @{ name = 'cache_status' }
    @{ name = 'cache_clear' }
)
$calls | ConvertTo-Json -Depth 8 | & $tool run -
```

MCP 在 `scene_open` 后调用 `scene_preview`，参数 `{"maxEdge":1024}` 返回可显示的 PNG。用 `scene_tree` 找到图片图层后，调用 `layer_preview` 并提供 `{"id":7}` 一类的参数。图集可传 `frame`，视频可传 `timeMs`。输出文件受 MCP 写入根目录约束。

## 范围与限制

- 解析 TEXV0005、TEXI0001、TEXB0003/0004，识别未压缩和 LZ4 块。按需读取所选页面的最高分辨率层级，静态图从左上角裁掉存储填充。图集支持 TEXS0003 正向、轴对齐的帧区域。BC1/BC2/BC3 只展开与选区相交的块。
- PNG、JPEG 和 RGBA8 按原图解码。R8 显示为灰度，RG8 显示为红绿通道、蓝色置零，两者显示时补不透明 Alpha。这是检查数据的显示约定。材质着色器可另行解释这些通道。
- 默认缓存 128 MiB，按解码后的字节数淘汰最久未使用项。预算设为 0 或单张图片超过预算时直接返回，不保留像素。另有 4 MiB 头部缓存。关闭或更换文档会重建缓存。预算不包括当前画布、缩略图、临时解压内存和外部解码进程。交互时额外保留约 64 MiB 以内的缩小图及至多 32 MiB 的原尺寸透明度掩码。掩码预算用尽后按缩小图点选，极细边缘可能不精确。单个块限制 256 MiB，单张预览限制 64 Mi 像素。
- 合成按对象数组顺序叠放，使用正交投影、左下角坐标、父级平移、缩放、Z 轴旋转、对齐、显隐、颜色和透明度。使用绑定的默认值。基础图层取第一道材质的第一张纹理，忽略骨骼变形和额外通道。跳过承载特效的纯色图层，避免用实心矩形覆盖画面。
- 使用系统字体近似显示文本。静态预览不运行脚本、动画、粒子、着色器或相机运动。当前验证覆盖贴图像素、合成路径及两种接口的一致性。原生播放器的最终叠放、混合和动态行为尚未对照。
