# SceneScript 编辑与检查

## 编辑一项属性

- 选中图层后按 `F9`。左上角可切换到「全部脚本」，按图层、名称或 JSON 路径过滤。没有脚本的属性显示横线，选择后可以输入代码，或从模板开始。锁定的图层只读。
- 函数下拉框与诊断列表可以跳转到源码。按 `Ctrl+G` 输入行号并回车，`Ctrl+Space` 或 `Alt+/` 请求补全。指定本机播放器或安装目录的 assets 后可以读取本机 API 和模板。没有配置时仍可使用本地符号、关键词和基础模板。
- `Ctrl+F` 查找，`Ctrl+H` 替换，`F3` 与 `Shift+F3` 前后定位，支持区分大小写和全字匹配。整批替换可以一次撤销。Tab 与 Shift+Tab 调整缩进。在编辑器内 `Ctrl+Z` 只撤销草稿文本。
- 「输入参数」修改已有参数，保留用户绑定。「解除脚本」仅移除对应属性的源码。`Ctrl+S` 将当前属性的一组修改作为一次文档操作应用，在主窗口可撤销和重做。要在磁盘上保留结果，请另存场景包或导出工程。
- 动态预览运行时应用会重新加载工程并在原生播放器中执行脚本，请只在可信工程使用。存档值可能与实时值不同。静态分析不推断脚本执行结果。

[CLI 和 MCP 共用的脚本命令](tools.md)分别为 `script_list`、`script_targets`、`script_get`、`script_check`、`script_complete`、`script_templates`、`script_find` 和 `script_edit`。

## 0.14.1 · 技术选择

- [VS Code 1.97.2 · findController.ts](https://github.com/microsoft/vscode/blob/e54c774e0add60467559eb0d1e229c6452cf8447/src/vs/editor/contrib/find/browser/findController.ts)（MIT）。查找状态与文档分开保留，向前和向后跳转，整批替换为一次文本撤销。
- [Monaco 0.52.2 · languageFeatures.ts](https://github.com/microsoft/monaco-editor/blob/v0.52.2/src/language/typescript/languageFeatures.ts)（MIT）。观察按模型变更延迟更新诊断、补全服务和页面关闭时释放订阅。WPE 继续使用原生 Qt 控件，无需 WebEngine、在线服务或 Node.js。
- [Qt Creator 15.0.1 · texteditor.cpp](https://github.com/qt-creator/qt-creator/blob/v15.0.1/src/plugins/texteditor/texteditor.cpp) 与 [syntaxhighlighter.cpp](https://github.com/qt-creator/qt-creator/blob/v15.0.1/src/plugins/texteditor/syntaxhighlighter.cpp)（Qt 商业许可证或 GPL-3.0-only WITH Qt-GPL-exception-1.0）。参考独立的行号区、可视行滚动与文本块高亮。三者只作设计参考，不包含它们的实现。
- [Tree-sitter 0.25.10 解析器](https://github.com/tree-sitter/tree-sitter/blob/da6fe9beb4f7f67beb75914ca8e0d48ae48d6406/lib/include/tree_sitter/api.h)与 [JavaScript 0.25.0 语法](https://github.com/tree-sitter/tree-sitter-javascript/blob/44c892e0be055ac465d5eeddae6d3e194424e7de/grammar.js)（均为 MIT）。构建时校验固定归档的 SHA-256，只静态链接 C 解析库和已生成的语法，不运行代码生成器。随发行目录附上两个项目和 Unicode 的许可证。参照 [解析接口](https://tree-sitter.github.io/tree-sitter/using-parsers/2-basic-parsing.html) 和 [错误节点](https://tree-sitter.github.io/tree-sitter/using-parsers/queries/1-syntax.html)，直接对 Qt 的 UTF-16 文本建立语法树，提取缺失节点、解析错误、声明与标记。这里的语法检查不能保证引擎运行结果正确。
- [Wallpaper Engine SceneScript 参考](https://docs.wallpaperengine.io/en/scene/scenescript/reference.html)和[基础教程](https://docs.wallpaperengine.io/en/scene/scenescript/tutorial/basics.html)。脚本属于指定属性，事件函数可读写其他属性。属性值、脚本输入、用户绑定和动画要分别保留。仅从用户指定的安装目录读取本机 API 类型声明，不复制引擎文件到发行目录。

31 包里发现 1,205 个含字符串脚本的属性，其中 156 份源码互异，882 个同时含脚本输入，32 个同时有动画，22 个同时有用户绑定。最长源码长 48,577 个 Unicode 码点。S05 图层 13 的三段视频混合权重脚本位于效果通道参数，S24 有脚本绑定在父组位置、时钟文字和缩放上。应保持这些结构，不把第一帧或存档值当成运行时状态。

## 文档与验证

脚本编辑按图层 ID 和 JSON Pointer 寻址。直接修改源码时只替换对应的 JSON 字符串，编辑输入时只改该值。移除脚本保留存档值、脚本输入、用户属性、动画和其他未知字段。程序不会在打开、检查或保存时执行脚本。空字符串不能用作移除命令。编辑器拒绝语法错误，已有无效源码仍可读取、完整导出或修复。

`tools/verify_scripts.py --source` 通过 CLI 和 MCP 逐一核对 1,205 个绑定和 156 份不同源码。S28 图层 108 的 visible 在第 7 和 53 行两次导出 update，程序标出重复声明。此项为编辑器静态诊断，未假定原生引擎拒绝加载该场景。所有工程均修改一处、撤销、重做、另存并重开，24 份替换原有源码，7 份增加脚本。S16 先确认锁定拒绝，再在副本中解锁编辑并重新锁定。逐包检查编辑区域外的 JSON 字节和共 2,800 项其他资源，两个接口的输出包逐字节一致。实际安装的 API 提示及十个脚本范例均已离线检查。

`--player` 仅验证自行创建的红色方块，原始中心 x=90。绑定位置和颜色，导出后重开并用真实播放器取帧，绿色中心先后出现在 x=210 和 x=510。移除两段脚本再次导出，红色中心恢复到 x=90。每组状态检查三个位置的连续三帧，CLI 与 MCP 各三组。源样本没有在这项试验中运行。

### 0.14.1 发行目录复核

- 源码提交 `04be1f5`。Release 构建通过 CTest 6/6。工作室深色和经典浅色的 F9 窗口均由用户验收保留。实窗测试检查了语法标色、函数跳转、缩进、输入修改、替换、错误阻止提交、错误定位和撤销。
- 仅用 Windows 系统路径从独立解压目录载入全部 32 个 DLL，通过 108 项工具目录与 CLI/MCP 调用对照。深色、浅色、跟随系统均启动，Windows 窗口测试器 20 项通过（含初始化和清理）。
- 使用同一发行目录完成上文脚本回归和 18 个原生标记帧检查，另验证 31 个 Scene、686 个 TEX（636 静态、25 图集、25 视频）及 25 个视频末帧。15 个 Video 工程导入、重开和定位不同画面通过。静态辅助合成仍有三处字体缺字和两处混合降级提示。
- `wpe-tools-0.14.1-Windows-AMD64.zip` 共 67,073,236 字节，SHA-256 为 `DAF6FEF895764D4C4AC5C39F0E9C2F6DD411F0DBEBEEB9F23E618B51EC52DD96`。本地保留独立解压目录。

## 0.14.2 · 原生回调与变量监视

[VS Code 的监视视图](https://github.com/microsoft/vscode/blob/1.97.2/src/vs/workbench/contrib/debug/browser/watchExpressionsView.ts)（1.97.2，MIT）把观察项与当前调试会话分开。[Godot 4.4 的调试器](https://github.com/godotengine/godot/blob/4.4-stable/editor/debugger/script_editor_debugger.cpp)（MIT）分发栈帧和变量事件。这里借鉴列表与事件分离、按位置定位、不可读项单独报告的设计，没有引入源码或仿造引擎的调试协议。

[SceneScript 基础说明](https://docs.wallpaperengine.io/en/scene/scenescript/tutorial/basics.html)中的控制台日志在独立播放器中依赖日志级别。WPE 不更改设置、重启播放器或读取其他工程日志。使用[原生 shared 对象](https://docs.wallpaperengine.io/en/scene/scenescript/reference/class/Shared.html)在同一临时场景的脚本之间传递观测值。只使用用户选定、已启动的 Wallpaper Engine。需要显式信任该场景。它会运行整个项目的脚本，可能播放声音。

### 在编辑器中查看变量

按 `F9` 选择一个已经应用的脚本，停止常规动态预览后，按 `Ctrl+F9` 或点击「监视」。播放器路径由主窗口的「播放」菜单指定。选择导出函数和采样位置，再输入变量名。勾选信任后点击「开始采样」，可在采样中停止。表格依次给出存档值、工程默认值、选中记录的观测值和类型。双击记录跳到原始脚本行。脚本草稿应先应用到当前场景，无需写入磁盘。

如果一直没有命中，确认事件确实会发生。原生测试中，模块顶层读取 `engine.canvasSize.x` 的示例未收到 update 事件。相同工程改用常量或在 init 中读取均成功。编辑器对此给出提示，保留源码和修改权。

### 采样方式与限制

1. 在确认来源可信后，停止现有预览。语法树确定导出函数、返回语句以及代码块中的可选行。支持同步的具名导出函数。位置可选进入时、返回时、指定行执行前。嵌套函数的返回语句单独排除。目标行按源文件编号，从 1 开始。采样行是同一行第一条可独立插入观测代码的语句。
2. 工具只改写临时副本中所选的脚本字符串并追加原生纯色层。返回表达式只执行一次。指定行与返回时可以读取当前作用域中已初始化的局部变量。异常会保留并重新抛出，报告所能定位的最近语句行。监视名称限一至四个变量或点分成员，不支持调用和任意表达式。成员访问仍可能触发脚本定义的 getter。
3. 每次采样使用唯一命名的原生窗口，只读取它自己的 WGC 帧。脚本用原生颜色传达当前值，同帧携带临时会话标识、递增命中次数、引擎时间、源行和完整性校验。只接受所有采样区中心像素一致、标识和校验正确的帧。无可信样本时区分未收到事件和画面校验失败。用户相机、摇动、遮挡、色彩处理等都可能妨碍读取。监视图形不会出现在常规预览或用户的导出工程中。
4. 观测值支持数值、布尔、字符串（最多 16 个 UTF-16 代码单元，截断有标志）、空值和 Vec2/3/4。不可用的变量、未定义值和未展开对象单独显示。存档值与用户属性默认值从原文读取，不能推断本次运行值。
5. 采样是有时限的独立回放。回调可以在相邻捕获之间运行多次，单次事件可能只出现一次。命中次数可以不连续。临时层和监视代码可能影响时间、图层枚举以及访问有副作用的成员。一次采样无法代表原预览的同一时刻，也无法暂停、修改变量或单步控制官方播放器。异常行是语句范围提示，无法恢复任意调用栈。

### 验证

- `tools/verify_watch.py --source` 通过 CLI 与 MCP 复核 31 个 Scene 的 1,205 处绑定。1,202 处找到可观察回调，1,108 处含 update。S15 图层 2916 的源码已注释，S29 图层 130 没有具名导出函数。S28 图层 108 有重复导出。共识别 1,829 个导出回调、10,068 个语句行。这是静态可定位数量，没有把它算为已播放数量。
- `--player` 在新建测试工程上验证入口、返回、局部变量、Unicode、布尔、向量、独立错误、未触发的分支和第 3 行脚本异常。另存的包在采样及撤销回初始状态后逐字节一致。Qt 测试覆盖会话串帧、画面损坏、注入式输入被拒绝、嵌套回调及过期源码。
- 同时给出两项参数时另取已人工检查且摘要匹配的 S05 和 S24 声明。S05 仅保留图层 13、原四张视频 TEX、模型、材质和原混合着色器。分三次读取实际权重，用同帧的引擎时间验证对应时段的值。这没有覆盖全天的所有过渡边界。S24 单独保留父组位置与时钟、帧率文字脚本及输入。父组的存档值约为 (3445.42, 563.92)，滑块输入初值是 (0.5, 0.5)，工程默认值为 (0.92400002, 0.193)。实际返回约 (3548.1601, 416.88)。时钟与本地时间对照，帧率文本确认更新。这组测试没有比对原字体、完整遮挡或动态帧率的绝对偏差。

### 0.14.2 Windows x64 发行验证

独立目录 `dist/wpe-tools-0.14.2-Windows-AMD64/`。程序与数据基线为 `baaca68`。ZIP 为 67,242,247 字节，SHA-256 为 `FCD23D5D0951FC25F4BFAA3051F4ED042DBABDA576EA5536071FD9213FA11060`。未公开发布。

- CTest 七组通过。仅使用 Windows 系统路径检查 32 个 DLL、三种主题启动、20 项 Windows 界面测试及 110 个 CLI 和 MCP 工具。两套 Ctrl+F9 窗口的实际测试均收到八条记录，用户反馈为「通过，保留这版」。
- 独立目录重新验证全部 31 个 Scene 的脚本读写，2,800 项原有资源保持不变。686 张 TEX 和 25 个内嵌视频末帧与解码基准一致。15 个 Video 工程的导入与寻帧复核通过。
- 发行版 CLI 和 MCP 分别取得 18 条自建工程回调记录、9 条 S05 权重记录和 18 条 S24 位置或文字记录。均定位到故意抛出的第 3 行异常，未触发的回调没有返回伪造读数。
