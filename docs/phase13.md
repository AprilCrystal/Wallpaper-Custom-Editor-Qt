# 阶段 13 · 原生动态编辑

## 开发前的参考和验证方法

- [Krita 5.2.9 · KisSignalCompressor](https://github.com/KDE/krita/blob/ac6cae86d02ce033e81f20f70fdda10aa4fd8dfb/libs/global/kis_signal_compressor.cpp)，GPL-2.0-or-later。比较连续信号结束后触发和首项立即触发。连续微调适合先显示目标位置、结束后发送最后一次结果。保存、取消、撤销不能等待定时器自行处理。
- [Blender 4.4.0 · view3d_select.cc](https://github.com/blender/blender/blob/05377985c527e36f04c241610e7332b7828e0cdf/source/blender/editors/space_view3d/view3d_select.cc)，GPL-2.0-or-later。参考光标下多物体的候选菜单和循环选择。原生窗口只提供颜色帧，没有物体编号缓冲区。编辑器需提供可核对的图层名、ID 和命中依据。
- [Godot 4.4 · EditorInspector](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/editor/editor_inspector.cpp)，MIT。参考草稿和确认修改分开、多个值合并撤销。这里继续使用 Qt 的信号、控件和文档撤销栈。上述项目仅用于研究交互与架构，未引入源码或运行时依赖。
- [Wallpaper Engine 命令行](https://help.wallpaperengine.io/en/functionality/cli.html)支持通过窗口名应用属性。[属性类型说明](https://docs.wallpaperengine.io/en/scene/userproperties/overview.html)和 [SceneScript 属性变化事件](https://docs.wallpaperengine.io/en/scene/scenescript/reference/event/applyUserProperties.html)解释了默认值与运行时回调的关系。普通场景对象变更和保留播放时间的完整工程重载没有对应的公开接口。

## 工程属性与原生更新

只修改现有 `general.properties` 的值。保留原始属性定义、未知字段、绑定的图层存档值和脚本。分组、说明与纹理选择器先保留只读。完整工程保存包含 project.json，单独保存场景包不能表示这类更改。属性名及文字只供本地显示，不解析远程图片或链接。

播放器由用户指定，软件只操作自己创建的具名窗口。使用 Windows 互斥量串行化命令，校验窗口名、句柄、进程和可执行文件。快速路径要求当前文档的场景和资产版本不变、属性定义相同、变化仅涉及经过类型检查的开关、数值和 RGB。限制命令长度与属性键字符。多项修改中有不兼容项则整体使用重载。命令发送成功仅表示播放器接受了命令，不能据此宣称任意属性一定产生预期画面。

`tools/verify_properties.py` 不指定播放器时完成 31 包的 CLI 与 MCP 测试。1,505 条定义共 1,253 项可改默认值，其中 442 个开关、457 个滑块、240 个颜色、67 个下拉选项和 47 个输入框。1,121 项满足当前快速更新的类型和键名要求。各个样本都完成整组更新、无效输入、撤销、重做、导出、重开检查。逐包核对导出 scene.pkg 与原包字节一致，未写入源 project.json。

指定运行中的播放器时，只测独立生成的 640 × 360 工程。红蓝色块、中间透明度、右侧显隐同时变化。独立计时标记在原生 SceneScript 中累加帧间隔并平移。对齐判据是检测到三处预期 RGB，计时标记保持前进且窗口名不变。包括撤销和重做，CLI 与 MCP 各 11 次全部符合。首次测试两端中位数为 163 和 140 毫秒，计时标记左缘分别从 47 移至 109 和 97。该实验不能推断脚本自行重置的逻辑、调试窗口或任意整包重载保持时间。

F8 窗口经过工作室深色、经典浅色实窗测试。覆盖键名搜索、单项还原、整组应用、取消和历史恢复。两套布局均获用户确认。
