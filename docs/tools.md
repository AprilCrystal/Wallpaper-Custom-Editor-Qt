# WPE Tools 0.3 · CLI 和 MCP

`wpe-tools.exe` 提供 26 个操作，直接运行 CLI 或由 MCP 客户端启动均可。它使用 Qt 的场景文档模型，每个进程持有一份当前文档、一条撤销历史和一份贴图缓存。使用便携包时，请解压整个目录并保留随附的 DLL 和插件。[查看图形窗口与贴图示例](preview.md)。

## 第一次编辑

在 EXE 所在目录打开 PowerShell，先查看场景中的图层 ID 和名称。将示例文件路径换成自己的输入。

```powershell
$pkg = 'D:\samples\scene.pkg'
$tree = .\wpe-tools.exe --open $pkg scene_tree | ConvertFrom-Json
$tree.nodes | Format-Table id, parent, kind, name
```

以下示例把第一个图层重命名，撤销、重做并保存到用户目录下的新包。保存前原包一直只读。输出文件应当不存在。

```powershell
$layer = $tree.nodes[0].id
$output = Join-Path $HOME 'WPE-edited.pkg'
$calls = @(
    @{ name = 'scene_open'; arguments = @{ input = $pkg } }
    @{ name = 'scene_set'; arguments = @{ id = $layer; path = '/name'; value = '示例图层' } }
    @{ name = 'scene_undo' }
    @{ name = 'scene_redo' }
    @{ name = 'scene_save'; arguments = @{ output = $output } }
)
$calls | ConvertTo-Json -Depth 8 | .\wpe-tools.exe run -
```

使用 PowerShell 7 的 UTF-8 管道传递中文。也可把数组保存到 UTF-8 文件后使用 `wpe-tools.exe run edits.json`。每次启动 EXE 都是新会话，单独执行修改命令而不保存，进程退出时修改会丢失。

| 入口 | 行为 |
| --- | --- |
| `tools` | 列出工具、参数约束和说明，与 MCP 的工具清单相同 |
| `[--open 文件或工作区] 工具名 [JSON 参数或 @参数文件] ...` | 同一进程中顺序执行，逐行输出结果 |
| `run 文件` 或 `run -` | 从文件或标准输入读取调用数组，遇到错误中止。此前已经保存的文件不会回滚 |
| `session` | 每行接收一个 `{"name":"scene_status","arguments":{}}` 形式的请求，返回带 `result` 或 `error` 的 JSON。出错仍可继续 |
| `mcp` | 启动 stdio 服务，标准输出仅发送 JSON-RPC，断开即结束会话 |

## 连接 MCP

在支持 stdio 的客户端中指向实际 EXE。下面以 `mcpServers` 配置为例。预先建立可写目录，使用与源样本分开的文件夹。配置格式由客户端决定。

```json
{
  "mcpServers": {
    "wpe": {
      "command": "D:/DESK/WPE/dist/wpe-tools/wpe-tools.exe",
      "args": ["mcp", "--root", "D:/DESK/WPE/workspace", "--read-root", "D:/samples"]
    }
  }
}
```

- `--root` 指定可读写目录，省略时使用进程当前目录。相对路径相对于该目录解析。`--read-root` 可重复指定额外的输入目录。请用绝对路径访问附加目录，并让它们与可写目录互不包含。
- 服务不监听网络端口。客户端初始化后调用 `tools/list` 和 `tools/call`。所有工具返回 JSON 对象，兼容版本还返回 `structuredContent`。工具调用失败时检查 `isError`。[MCP 会话规范](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle) [stdio 传输](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports) [工具接口](https://modelcontextprotocol.io/specification/2025-11-25/server/tools)
- 同一进程中先调用 `scene_open`，后续查询和编辑使用当前文档。建议先读取 `scene_tree`、`scene_bindings` 及相关属性，保存前核对 `scene_status`。

## 工具清单

参数后的问号表示可选。对象 ID 使用整数，`path` 为 JSON Pointer。指定 ID 时从该对象起算，省略时从场景根起算。斜杠和波浪线在键名中分别编码为 `~1` 和 `~0`。

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `pkg_list` | input | 包版本、数据区起点、有序索引 |
| `pkg_extract` | input, entry, output | 只导出指定包内路径，返回目标路径 |
| `pkg_unpack` | input, output | 创建新工作区，返回目录路径 |
| `pkg_pack` | input, output | 按工作区清单生成新包，返回目标路径 |
| `scene_open` | input, project?, discard? | 打开包或阶段 1 工作区并返回状态。优先使用显式指定的项目元数据，也可自动读取同目录的 `project.json` |
| `scene_status` | 无 | 版本、对象和根节点数量、控件数量、是否已修改、撤销重做步数 |
| `scene_tree` | 无 | 根 ID 数组及按原始顺序排列的节点，节点含子 ID 数组。根节点无 parent 字段 |
| `scene_get` | id?, path? | 返回 `value`。省略路径可读取整个对象或场景，保留原始绑定结构 |
| `scene_resources` | id? | 资源引用边、状态计数和解析诊断，按需限制到某一层 |
| `scene_controls` | 无 | 外部工程中 `general.properties` 的控件定义，只读 |
| `scene_bindings` | id? | 列出默认值、用户控件引用、关联状态、脚本和动画标记 |
| `scene_set` | id?, path, value | 设置已有标量属性或绑定默认值，返回状态 |
| `scene_bind` | id?, path, user | 关联用户控件，或用 null 取消关联。保留其他绑定信息，返回状态 |
| `scene_undo` | 无 | 撤销一步，返回状态 |
| `scene_redo` | 无 | 重做一步，返回状态 |
| `scene_save` | output | 另存为新的 PKG 并标记当前状态已保存，保留撤销历史 |
| `scene_close` | discard? | 关闭当前文档，释放工作区快照和历史 |
| `tex_list` | 无 | 返回 `entries`，每项含包内路径 `entry` 和字节数 `bytes`，不解码 |
| `tex_info` | entry | 只查头部、实际尺寸、存储尺寸、格式、标记、页面和图集帧数 |
| `tex_preview` | entry, frame?, timeMs?, maxEdge?, output?, metadataOnly? | 解码单张 TEX，返回图像和帧信息 |
| `layer_preview` | id, frame?, timeMs?, maxEdge?, output?, metadataOnly? | 沿模型和材质定位图层原图，返回模型、材质、贴图路径或纯色填充和诊断 |
| `scene_preview` | maxEdge?, output?, metadataOnly? | 按当前文档默认值静态合成，返回绘制、隐藏、失败计数和诊断 |
| `ui_preview` | layout?, theme?, width?, height?, output?, metadataOnly? | 在隐藏的 Qt 窗口绘制当前场景及完整界面，返回界面 PNG、布局、主题和像素比 |
| `cache_status` | 无 | 获取贴图缓存预算、用量、图片数、头部数及命中、未命中、淘汰、绕过计数 |
| `cache_set` | limitMiB | 设定 0 至 2048 MiB 的预算，立即淘汰超额图片，返回新状态 |
| `cache_clear` | 无 | 清除当前会话的图片和头部缓存并返回状态，保留累计计数 |

### 预览参数和错误

- `ui_preview` 的 `layout` 可选 `studio` 或 `classic`，`theme` 可选 `dark`、`light`、`system`。默认工作室深色，1280 × 820 逻辑像素。宽 700 至 2560，高 480 至 1600。返回 `resolvedTheme` 及 `devicePixelRatio`。此工具只绘制当前工具进程自己的控件，不截取桌面，不改动桌面应用的设置。

- `entry` 使用 `tex_list` 返回的精确包内路径。图集的 `frame` 从 0 起算，视频的 `timeMs` 为非负毫秒。两者默认均为 0，表示首帧。越界的帧或不适用于对应格式的非零参数会报错。
- `maxEdge` 默认 1600，取值 0 至 32768。0 表示原尺寸，正数只缩小不放大。`width`、`height` 为原始预览尺寸，`renderWidth`、`renderHeight` 为结果尺寸。`rgbaSha256` 按实际结果从上到下、从左到右的非预乘 RGBA8 字节计算。
- 默认 CLI 返回 `pngBase64`，MCP 通过独立的 `image/png` 内容块返回同一张 PNG，元数据另以文本和兼容版本的结构化字段返回。使用 `output` 可写入新的 PNG 文件，使用 `metadataOnly: true` 可只取尺寸、摘要及诊断。两者互斥。仅需读取头部时使用 `tex_info`。
- 单图解码、读取或输出失败不会更改场景及撤销历史。合成中遇到问题时继续绘制可用图层，查看 `issues` 中的 `id`、`code`、可选 `detail`，以及 `failed` 计数。引擎内置图层和特效限制单独列出。预览可能改变缓存计数。

## 编辑与资源边界

- 编辑位置时传入类似 `{"id":16,"path":"/origin","value":"1921 1080 0"}` 的参数。坐标是空格分隔的字符串。编辑绑定显隐时传入 `{"id":16,"path":"/visible","value":false}`。工具定位并替换默认值，不能直接改写 `/visible/script` 等绑定元数据。
- 新建或改绑用户控件时，先通过 `scene_controls` 检查控件名和类型。可以传入 `{"id":16,"path":"/visible","user":"enabled"}`，也可把 user 指定为 `{"name":"mode","condition":"value == 1"}`。控件必须存在。程序不求值条件、不执行脚本或动画，也不自动推断控件与字段在运行时是否兼容。
- 未加载工程描述时，控件引用标为 `noProject`。已加载但缺少对应控件时标为 `missing`。引用存在时标为 `resolved`。资源图中 `local` 表示精确匹配包内路径，`external` 根据常见引擎路径前缀推断，`unresolved` 表示未匹配。图中的路径不会用来打开包外文件。
- 另存只产生 PKG，不复制外层工程、封面或发布身份。重新打开副本时，可通过 `project` 显式传入保留的工程描述。打开解包工作区会先在临时目录创建快照，修改通过另存写入新包。
- 路径不存在、类型不符、改动 ID 或父级、空撤销栈、已有输出文件都会报错。未保存时，重新打开或关闭文档需要先保存或明确传入 `discard: true`。CLI 直接调用或批处理失败时退出码为 1。文档处理上限为 32 MiB，单份依赖 JSON 的解析上限为 16 MiB。
