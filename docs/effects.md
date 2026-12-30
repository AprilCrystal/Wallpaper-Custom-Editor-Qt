# 0.16.2 效果与通道

## 源码参考

- [Godot 4.4-stable 的 VisualShader::can_connect_nodes](https://github.com/godotengine/godot/blob/4.4-stable/scene/resources/visual_shader.cpp#L1178-L1224) 检查端口、类型及连接关系。[VisualShaderEditor 的连接处理](https://github.com/godotengine/godot/blob/4.4-stable/editor/plugins/visual_shader_editor_plugin.cpp) 在创建撤销操作前验证连接。WPE 同样先验证完整草稿，材质、着色器、图层引用及纹理一次入栈。项目采用 [MIT](https://github.com/godotengine/godot/blob/4.4-stable/LICENSE.txt)。
- [OBS Studio 31.0.0 的 effect.c](https://github.com/obsproject/obs-studio/blob/31.0.0/libobs/graphics/effect.c#L195-L256) 以通道顺序组织着色器绑定和切换。WPE 在界面和工具中分别展示每个通道的材质、输入和输出，渲染交给原生播放器。[OBS GPLv2 许可](https://github.com/obsproject/obs-studio/blob/31.0.0/COPYING)。没有从这两个项目复制代码或引入依赖。
- [Wallpaper Engine 着色器说明](https://docs.wallpaperengine.io/en/scene/shader/overview.html)、[变量与常量](https://docs.wallpaperengine.io/en/scene/shader/variables.html)、[语法](https://docs.wallpaperengine.io/en/scene/shader/syntax.html)用于核对材质、采样器和着色器约定。下列文件统计来自操作者指定的本机安装和工坊样本。

## 本机格式

手工指定的 2.8.52 资产库内有 48 份顶层效果定义，其中一份是没有名称的空模板。47 个具名效果中有 37 个单通道、10 个多通道。31 个场景里共有 837 个效果实例，单通道 714 个，双通道 106 个，三通道 1 个，四通道 2 个，五通道 14 个。

- 一个效果定义按顺序引用材质，材质再指向着色器对。模板的内部依赖以自己的目录为起点。导入工程后按包根解析。只复用逐字节一致的文件，不覆盖同名依赖，不扫描预览或兼容副本。
- `previous` 是本次效果的输入。具名中间纹理由 `fbos` 定义，`bind` 按槽读取，`target` 写入。鼠标涟漪、运动模糊和流体模拟有跨帧读写，后两者还包含复制或交换操作。新建链路不接受无来源的前向引用。
- 流体模拟模板的数组末尾存在多余逗号。仅在读取效果定义时跳过字符串外的尾逗号。保存时沿用原始字节，严格的场景文档和用户配置解析器保持不变。
- 水流、水波纹和折射带有 PNG 和 `.tex-json`。导入时同时保留依赖字节、生成不带多级缩略图的平铺 TEX。折射使用双通道 RG8，其余两种采用 RGBA8。

## 模板验证

`tools/verify_effect_templates.py` 对指定的 47 个具名模板逐一检查文件、引用、通道参数、撤销重做、依赖复用和双向重开。CLI 和 MCP 的 47 份场景包及 47 份展开工程分别逐文件一致。核过 267 份定义和依赖，87 个通道中有 3 个复制或交换命令、7 处跨帧读取。3 份编译后的 TEX 与各自源图的有效通道逐像素一致。31 个场景中读到 837 个效果实例，含 123 个多通道实例。每包新增图层测试通道参数编辑，2,800 个非场景资源保留原字节。

`tools/verify_blur_pixels.py` 生成十个黑白色块，每一行同时显示参照、横向、纵向、双轴、遮罩五种设置。在指定播放器中串行打开 CLI 和 MCP 分别导出的包。每组采样 12 帧，全部得到相同剖面。跨过矩形两条边，亮度介于 5 和 250 之间的采样数如下。

| 原生模板 | 未加效果 X/Y | 增大水平通道 X/Y | 增大垂直通道 X/Y | 双轴 X/Y | 遮罩左/右边沿 |
| --- | --- | --- | --- | --- | --- |
| 精确模糊，2 通道 | 2/2 | 28/2 | 2/28 | 28/28 | 14/1 |
| 模糊，4 通道 | 2/2 | 52/8 | 8/52 | 52/52 | 26/1 |

每个遮罩右沿及相邻区域的 48 个红通道采样与同帧参照完全一致。结果只证明这两个原生模板的通道方向和遮罩行为，不能据此推断所有模板都已实际播放或跨显卡像素一致。
