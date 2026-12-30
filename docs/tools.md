# WPE Tools 0.20.1 · CLI 和 MCP

`wpe-tools.exe` 的 CLI 和 MCP 共用 **172 个工具**。每个进程独立维护当前文档、画布选择、撤销历史、贴图缓存和原生预览窗口。桌面窗口与命令行进程之间通过保存的文件交换内容。使用便携包时，请解压整个目录并保留随附的 EXE、DLL 和插件。

[项目导出与重开](export.md) · [画布编辑与回归验证](canvas.md) · [资产查找与导出](assets.md) · [贴图预览](preview.md)

## 从图片创建壁纸

无需已有场景包。在 `wpe-tools.exe` 所在目录打开 PowerShell 7，准备一张本地图片。以下示例新建 1920 × 1080 场景，导入图片，按选中层调整不透明度，最后导出包含 `scene.pkg` 和 `project.json` 的完整项目。把图片路径和输出目录换成自己的路径，输出目录须尚未创建。

```powershell
$image = (Resolve-Path '.\input\sky.png').Path
$target = Join-Path $HOME 'WPE-sky'
$calls = @(
    @{ name = 'scene_new'; arguments = @{ title = '云海'; width = 1920; height = 1080; background = '#172435' } }
    @{ name = 'image_import'; arguments = @{ path = $image; name = '远景' } }
    @{ name = 'canvas_opacity'; arguments = @{ opacity = 0.9 } }
    @{ name = 'project_export'; arguments = @{ output = $target } }
)
$calls | ConvertTo-Json -Depth 8 | .\wpe-tools.exe run -
```

如需给图层添加效果，先查本机模板。把 `$assets` 指向实际的 Wallpaper Engine 资产目录。模板目录与图片输入都可保持只读。

```powershell
$assets = (Resolve-Path '.\assets').Path
$query = @{ root = $assets } | ConvertTo-Json -Compress
$catalog = .\wpe-tools.exe effect_list $query | ConvertFrom-Json
$catalog.effects | Select-Object name, parameters
```

例如，本机列出了 `scroll` 且参数中包含 `speedx` 时，可以打开刚才的项目，找到图片层并向新目录导出添加了滚动效果的版本。静态合成用于检查构图，动态效果需通过[原生播放器预览](#原生播放器预览5-个)确认。

```powershell
$tree = .\wpe-tools.exe --open $target scene_tree | ConvertFrom-Json
$layer = ($tree.nodes | Where-Object kind -eq 'image' | Select-Object -First 1).id
$calls = @(
    @{ name = 'scene_open'; arguments = @{ input = $target } }
    @{ name = 'effect_add'; arguments = @{
        id = $layer; root = $assets; name = 'scroll'; parameters = @{ speedx = 0.3 }
    } }
    @{ name = 'project_export'; arguments = @{ output = (Join-Path $HOME 'WPE-sky-scroll'); title = '流云' } }
)
$calls | ConvertTo-Json -Depth 8 | .\wpe-tools.exe run -
```

## 自定义多通道效果

在同一进程先调用 `effect_program` 传入图层 `id`。返回的 `presets` 包含 `gain`、`negative` 和 `mix`，可直接用作通道对象。下例使用 PowerShell 7，从刚导出的图层创建一个先调增益再反相的效果。请把 `$target` 和 `$layer` 换成自己的工程路径和图层编号。

```powershell
$idJson = @{id = $layer} | ConvertTo-Json -Compress
$draft = .\wpe-tools.exe --open $target effect_program $idJson | ConvertFrom-Json
$program = @{name = '反相'; passes = @($draft.presets.gain, $draft.presets.negative)}
$argsFx = @{id = $layer; program = $program}
$calls = @(
    @{name = 'scene_open'; arguments = @{input = $target}}
    @{name = 'effect_build'; arguments = $argsFx + @{validateOnly = $true}}
    @{name = 'effect_build'; arguments = $argsFx}
    @{name = 'effect_stack'; arguments = @{id = $layer}}
)
$calls | ConvertTo-Json -Depth 12 | .\wpe-tools.exe run -
```

这段演示只打印结果，不写回磁盘。要降低亮度并导出，请在同一批请求中追加 `effect_update` 和 `project_export`。在 `effect_update` 传入图层 `id`、新效果的零基 `index`、`pass:0` 和 `parameters:{"gain":0.5}`。MCP 在同一会话使用完全相同的参数。修改已有自定义效果时先用 `effect_program` 传入 `id` 和 `index`，连同当前返回的 `expected` 一起提交。每次修改实例后重新读取版本。

`program` 包含名称 `name` 和 1 至 8 项的数组 `passes`。每项使用唯一 `key`（1 至 24 位，小写字母开头，可含小写字母、数字及下划线），分辨率除数 `scale`（1、2、4、8，末项固定 1），顶点源码 `vertex`（推荐 `"auto"`）、片元源码 `fragment` 和 1 至 4 项的数组 `inputs`。以 `last` 引用上一通道，首项等同原图。以 `source` 引用原图，或填入前面某一项的键。额外槽还能填 `tex:materials/example.tex`。槽号按数组位置对应 `g_Texture0` 至 `g_Texture3`。运行时以原生播放器实际编译为准。详见[格式、限制和测量](effects.md)。

## 在效果槽中绘制遮罩

CLI 会话和 MCP 在同一文档上维护一个草稿。先用 `effect_stack` 查询效果下标、通道、槽位和采样方式。坐标是遮罩像素，原点在左上，图层变换不影响坐标。一次调用对应一笔。应用后使用文档撤销。

| 工具 | 参数 | 用途 |
| --- | --- | --- |
| `mask_open` | id, index, pass?, slot | 加载强度或方向遮罩，返回尺寸、类型、来源和历史状态 |
| `mask_stroke` | points, radius?, strength?, feather?, erase?, angle? | points 为 x、y 对象数组。半径 0.5 至 1024 像素，强度和羽化为 0 至 1。仅方向笔接受角度，向右为 0，顺时针为正 |
| `mask_preview` | output?, metadataOnly?, overlay? | 读取 PNG 或像素摘要，可叠加底图 |
| `mask_undo` / `mask_redo` | 无 | 撤销或重做一笔 |
| `mask_apply` / `mask_cancel` | 无 | 一次写入或丢弃整份草稿 |
| `native_check` | CLI 传 player，MCP 使用启动授权 | 只读检查播放器是否运行，报告同目录可用的另一版本，不启动进程 |

`scene_preview`、`ui_preview` 和 `layer_preview` 可传 `root` 指定本次读取模型、材质、贴图与字体的本机资产目录。先查工程，同名包内资源损坏时保留错误。传给 `scene_open.input` 的 MP4 或独立 Video 工程会创建按视频编码尺寸设置的新 Scene。结果的 `videoLayer` 给出图层 ID、尺寸、资源名和字节数。单独导入到已有场景用 `video_import`。视频层沿用 `layer_preview.timeMs`、画布变换、效果和原生预览命令，`scene_preview.videoLayers` 标识当前绘制的视频层。转换失败保留原工程和历史。

设置 `scene_preview` 的 `projectDefaults=true` 可对照工程默认属性投影，返回 `projection`，普通预览和编辑保持保存坐标。场景返回 `fontSources`，单层文本返回 `fontSource` 和 `fontFamily`。静态场景和单层预览的 `issueSummary.errors` 单独计数，`info` 按主题汇总对象编号。逐项记录保留在 `issues` 中，`severity` 区分 error 和 info。

## 编辑原生粒子

工作室和经典布局在选中粒子层后按 `Ctrl+F10`。工具会话可用下面的顺序从空白场景编辑。将 `assets` 换成手动指定的资产根。MCP 会话需要允许访问该目录。示例按本机基础模板的顺序设置寿命，其他模板先从 `particle_get` 确认行号。

```jsonl
{"name":"scene_new","arguments":{"title":"光点","width":1280,"height":720,"background":"#0a1122"}}
{"name":"component_add","arguments":{"root":"assets","name":"particle-basic"}}
{"name":"particle_templates","arguments":{"root":"assets"}}
{"name":"particle_get","arguments":{"id":1,"root":"assets"}}
{"name":"particle_fields","arguments":{"id":1,"root":"assets","section":"emitter","index":0}}
{"name":"particle_edit","arguments":{"id":1,"root":"assets","steps":[{"op":"set","section":"emitter","index":0,"values":{"rate":14,"controlpoint":1}},{"op":"set","section":"initializer","index":0,"values":{"min":1.2,"max":2.4}},{"op":"set","section":"controlpoint","index":1,"values":{"offset":"120 24 0"}},{"op":"set","section":"instance","values":{"size":0.7}}]}}
{"name":"asset_check","arguments":{"root":"assets"}}
{"name":"project_export","arguments":{"output":"lights","preview":false}}
```

`node` 留空表示根，`"0/1"` 指第一个子系统的第二个子系统。实例 `instance` 和系统 `system` 不传 `index`。其他分类 `emitter`、`initializer`、`operator`、`renderer`、`controlpoint` 和 `children` 用从零开始的行号。控制点 0 只读。查询 `particle_fields` 获取实际类型、数值范围、可写标志和绑定。

`set` 修改 `values`。前四种元素列表支持 `add`、`replace`（从 `particle_templates` 选择同类 `name`）、`move`（指定 `to`）、`remove` 和 `duplicate`。渲染器至多新增一项，已有渲染器可替换，不能复制。预演时使用与提交相同的资产目录和 `steps`。在 `particle_edit.expected` 传入原始 `signature` 可防止过期提交。预演中显示的是源文件名、源哈希和原始依赖检查，提交才会生成新文件。详见[粒子系统](particles.md)。

## 添加音频条和遮罩

以下 JSON 逐行传给 `wpe-tools.exe session`。先把 `assets` 改为本机库路径，准备一张 `mask.png`。全新场景的第一层 ID 为 1，编辑已有项目时请用返回的 ID。MCP 调用使用相同名称和参数。

```jsonl
{"name":"scene_new","arguments":{"title":"频谱","width":1280,"height":720,"background":"#192434"}}
{"name":"component_list","arguments":{"root":"assets"}}
{"name":"component_add","arguments":{"root":"assets","name":"audio-bars"}}
{"name":"effect_batch","arguments":{"id":1,"steps":[{"index":0,"parameters":{"Bar Count":32}},{"index":0,"visible":true}]}}
{"name":"effect_update","arguments":{"id":1,"index":0,"parameters":{"Bar Count":24,"Lower/Upper Bar Bounds":"0.2 1"},"combos":{"RESOLUTION":32}}}
{"name":"effect_add","arguments":{"id":1,"root":"assets","name":"opacity"}}
{"name":"effect_stack","arguments":{"id":1}}
{"name":"effect_mask","arguments":{"id":1,"index":1,"slot":1,"path":"mask.png"}}
{"name":"project_export","arguments":{"output":"spectrum","format":"packed"}}
```

使用 `asset_check` 的 `particleCheck` 查看粒子依赖。`ready=false` 时先核对返回的图层 id、path 和 reason，再修复或补齐清单。用与所选播放器相同的 assets 目录检查。参见[预览保护](native-preview.md#0151-启动前的粒子检查)。

## 图层混合模式

`canvas_blend_modes` 无需打开场景，按 0–32 返回编号和显示名。选择图片或文本后，`canvas_state` 返回 `blendMode`、`blendEditable`、`blendBound` 和实际图层的 `ignoresOpacity`。`canvas_blend` 可操作当前选择或显式给定的 id。以下是 CLI 会话每行输入的格式，MCP 使用相同的工具名和参数。

```jsonl
{"name":"canvas_blend_modes","arguments":{}}
{"name":"canvas_state","arguments":{"id":16}}
{"name":"canvas_blend","arguments":{"id":16,"mode":12}}
{"name":"scene_undo","arguments":{}}
{"name":"scene_redo","arguments":{}}
```

12 为柔光。编号 5 和 10 在图片和纯色图层上忽略不透明度，需用 `canvas_visible` 隐藏。文字保留字形覆盖率。目录中前者以 `ignoresOpacity` 表示，文字用 `textIgnoresOpacity`。绑定只更改默认值，未知编号保持只读。静态画布近似范围和原生测量详见[图层混合](blending.md)。

## 外部频谱纹理

对已打开的增强版音频条先调用 `effect_stack`。只有选中通道返回 `audioInput` 且 `editable=true` 时才能切换来源。下例以图层 571、第一个效果和第一个通道为例，使用无损 PNG 数据。另可将 `path` 换成 `texture`，值取自 `audioTextures` 的完整工程路径。MCP 仅能读取服务允许的路径。

```jsonl
{"name":"effect_stack","arguments":{"id":571}}
{"name":"effect_audio_source","arguments":{"id":571,"index":0,"pass":0,"mode":"external","path":"signal.png"}}
{"name":"audio_list","arguments":{"id":571}}
{"name":"effect_audio_source","arguments":{"id":571,"index":0,"mode":"internal"}}
{"name":"effect_audio_source","arguments":{"id":571,"index":0,"mode":"external"}}
{"name":"effect_audio_source","arguments":{"id":571,"index":0,"mode":"clear"}}
{"name":"scene_undo","arguments":{}}
```

`binding=project` 表示在工程中找到对应条目，赋值时另做解码校验。返回 `unassigned` 时当前槽位没有纹理。只有选择了外部模式时才需要补齐。运行时目标、受控值及通道路由只读。详见 [原生输入复核](audio.md)。

## 编辑已有项目

在 EXE 所在目录打开 PowerShell，先查看场景中的图层 ID 和名称。将示例文件路径换成自己的输入。

```powershell
$pkg = (Resolve-Path '.\input\scene.pkg').Path
$tree = .\wpe-tools.exe --open $pkg scene_tree | ConvertFrom-Json
$tree.nodes | Format-Table id, parent, kind, name
```

从上面的列表中选一个图片图层，把下方的 `16` 改为它的 ID。示例将图层向右移动 24 像素、向上移动 8 像素，再缩放并旋转。撤销和重做只影响最后一次变换。结尾依次导出界面截图、展开项目和单独的场景包。原包保持只读，三个输出路径都应当尚未创建。

```powershell
$layer = 16
$output = Join-Path $HOME 'WPE-edited.pkg'
$project = Join-Path $HOME 'WPE-editable'
$shot = Join-Path $HOME 'WPE-selection.png'
$calls = @(
    @{ name = 'scene_open'; arguments = @{ input = $pkg } }
    @{ name = 'canvas_select'; arguments = @{ id = $layer } }
    @{ name = 'canvas_drag'; arguments = @{ dx = 24; dy = -8 } }
    @{ name = 'canvas_transform'; arguments = @{ scaleX = 1.2; scaleY = 1.2; rotation = 15 } }
    @{ name = 'scene_undo' }
    @{ name = 'scene_redo' }
    @{ name = 'canvas_state' }
    @{ name = 'ui_preview'; arguments = @{ layout = 'classic'; theme = 'light'; output = $shot } }
    @{ name = 'project_export'; arguments = @{ output = $project; format = 'loose'; title = '画布练习' } }
    @{ name = 'scene_save'; arguments = @{ output = $output } }
)
$calls | ConvertTo-Json -Depth 8 | .\wpe-tools.exe run -
```

使用 PowerShell 7 的 UTF-8 管道传递中文。也可把数组保存到 UTF-8 文件后使用 `wpe-tools.exe run edits.json`。每次启动 EXE 都是新会话。要保留编辑结果，请在同一会话内调用 `project_export` 或 `scene_save`。只需要项目目录时，可删掉最后一条 `scene_save`。重开上面的项目可运行以下命令。

```powershell
.\wpe-tools.exe --open (Join-Path $project 'project.json') scene_status
```

| 入口 | 行为 |
| --- | --- |
| `tools` | 列出 CLI 工具、参数约束和说明。MCP 工具同名，`native_start` 的播放器授权方式不同 |
| `[--open 输入路径] 工具名 [JSON 参数或 @参数文件] ...` | 输入可选 PKG、解包工作区、项目目录或 `project.json`。同一进程中顺序执行，逐行输出结果 |
| `run 文件` 或 `run -` | 从文件或标准输入读取调用数组，遇到错误中止。此前已经保存的文件不会回滚 |
| `session` | 每行接收一个 `{"name":"scene_status","arguments":{}}` 形式的请求，返回带 `result` 或 `error` 的 JSON。出错仍可继续 |
| `mcp` | 启动 stdio 服务，标准输出仅发送 JSON-RPC，断开即结束会话 |

## 给普通图片添加骨架

在两种布局中选中普通图片，按 `Ctrl+Shift+F11`，设置横纵网格数。单击图像增添关节，拖动或用方向键微调，右键平移。选中某个关节再单击就能为它添加子骨骼。可调整父级、查看初始权重、修改动作列表。在窗口内撤销单步或取消全部，确定后整次创建记作场景的一步。再按 `Ctrl+F11` 细调动作和权重。

下面的调用数组适用于已打开的场景，假设图层 1 是一张普通图片。实际使用时可将第一步返回的 `signature` 填入 `rig_create.expected`。传入 `validateOnly:true` 只检查，不修改工程。

```json
[
  {"name":"rig_source","arguments":{"id":1}},
  {"name":"rig_create","arguments":{"id":1,
    "recipe":{"columns":12,"rows":8,"binding":"smooth",
      "bones":[{"name":"固定端","x":-40,"y":0},{"name":"自由端","parent":0,"x":40,"y":0}],
      "motions":[{"name":"摆动","fps":30,"lastFrame":30,"mode":"mirror"}]},
    "steps":[{"op":"frame","clip":1,"bone":1,"frame":30,"angle":20},
             {"op":"tween","clip":1,"bone":1,"frame":0,"end":30,"easing":"smooth"}]}},
  {"name":"rig_preview","arguments":{"id":1,"clip":1,"frame":15,"output":"motion.png"}}
]
```

`recipe` 的关节坐标以图片中心为原点，Y 向上。根节点索引 0，后续节点的 `parent` 默认指向前一个。初始绑定可选 `smooth` 或 `rigid`。动作 ID 从 1 开始，播放方式可选 `loop`、`mirror` 和 `single`。省略动作列表会创建一个 30 fps、末帧 60 的循环动作。默认播放第一项，`play:false` 仅创建数据。给四个只读工具传同一份 `recipe` 和 `steps` 可先检查待生成的网格。

## 编辑已有骨骼动画

选中图层，按 `Ctrl+F11` 打开骨骼与网格。也可在一个 CLI 会话或 MCP 连接里先用 `rig_list` 找到图层，再从 `rig_get` 读取动作和播放实例。下例假设图层 ID 为 10，动作 ID 为 45，有两根骨骼，末帧至少是 12。将这些编号换成所选模型的实际值。帧号、骨骼和顶点从 0 开始。旋转单位为度，位移以模型坐标表示，子骨骼位置相对于父骨骼。

```json
[
  {"name":"rig_get","arguments":{"id":10}},
  {"name":"rig_preview","arguments":{"id":10,"bone":1,"weights":true,"output":"weights.png"}},
  {"name":"rig_edit","arguments":{"id":10,"steps":[
    {"op":"weights","index":0,"influences":[{"bone":0,"weight":0.8},{"bone":1,"weight":0.2}]},
    {"op":"frame","clip":45,"bone":1,"frame":12,"angle":15},
    {"op":"tween","clip":45,"bone":1,"frame":0,"end":12,"easing":"smooth"}
  ]}},
  {"name":"rig_preview","arguments":{"id":10,"clip":45,"frame":6,"output":"middle.png"}},
  {"name":"scene_save","arguments":{"output":"posed.pkg"}}
]
```

预览单次姿态或笔划时把同一组 `steps` 传给读取工具。多个实例、脚本、裁剪与物理响应须在可信场景按 F5 验证。修改模型会写入独立资源，`asset_check.rigCheck` 检查 WPE 生成的引用和材质。参阅[编辑步骤及原生验证边界](puppet.md)。

## 编辑相机运动

在已有场景调用 `camera_path_get` 检查指定相机。省略 id 表示规划一台新相机。以下命令在同一个 `wpe-tools.exe session` 中操作，假定已有图层，且下一可用 ID 为 3。实际调用请以返回的 id 为准。

```jsonl
{"name":"camera_path_get","arguments":{}}
{"name":"camera_path_edit","arguments":{"steps":[{"op":"queue","queue":"sequential"},{"op":"create","name":"推近","fps":30,"length":120},{"op":"key","index":0,"frame":120,"x":24,"y":16,"zoom":1.5}]}}
{"name":"camera_path_sample","arguments":{"id":3,"index":0,"frame":60}}
{"name":"camera_path_edit","arguments":{"id":3,"steps":[{"op":"duplicate","index":0,"name":"备用"},{"op":"options","index":1,"visible":false},{"op":"key","index":1,"frame":45,"x":8,"interpolation":"smooth"}]}}
```

片段索引从 0 开始。`create` 与 `options` 支持 name、visible、length（1 至 1,000,000 帧）、fps（1 至 240）和 mode（single 或 loop）。`queue` 取 random 或 sequential。`move` 用 index 和 to 指定片段顺序，`remove` 移除片段。`key` 需要整数 frame 和至少一项 x、y、zoom，可选 linear、smooth 或 step 插值。`moveKey` 用 frame 和 to 移动关键帧，`removeKey` 删除该帧已有的点。

可把读取时的 `expected` 传给编辑调用来拒绝过期提交。一次最多 512 个操作、256 个片段、8 MiB 路径 JSON。给编辑加 `validateOnly:true` 可检查修改，不写文档。读取及采样可传入临时 steps。采样允许小数帧，只返回选定曲线的位置和倍率。脚本控制与队列运行效果请使用原生播放。详见[相机路径](camera-paths.md)。

## 属性时间轴

| 工具 | 参数 | 操作 |
| --- | --- | --- |
| `timeline_list` | id? | 按场景或图层列出轨道，统计通道与关键帧，保留组合关系 |
| `timeline_targets` | id | 列出支持的路径、类型、脚本及绑定状态、锁定状态 |
| `timeline_get` | id, path, steps? | 原始动画、基础值、可编辑状态。提供 steps 可预检草稿 |
| `timeline_sample` | id, path, frame, steps? | 读取辅助曲线原始通道和加上相对基础值后的结果。支持子帧，不运行脚本 |
| `timeline_edit` | steps | 原子编辑，1–4096 个命令，整批撤销和重做。活动画面须另行刷新 |
| `timeline_seek` | id, path, frame, trusted, player（仅 CLI）, steps?, keepOpen?, stabilize?, output?, metadataOnly? | 在临时副本定位所选原生动画组，返回同帧 PNG 与元数据。必须 trusted=true，MCP 启动时须指定 --player。keepOpen=true 时用 native_stop 结束 |

每条命令都有图层 `id` 和属性的 JSON Pointer `path`。从 `timeline_targets` 读取路径，如 `/origin`、`/alpha` 或 `/effects/0/passes/0/constantshadervalues/multiply`。下列为同一会话中的工具请求。执行后得到一条两秒的往返动画。若你的图层编号不同，请在每处替换。

```jsonl
{"name":"scene_new","arguments":{"title":"Travel","width":640,"height":360,"background":"#131e2e"}}
{"name":"solid_create","arguments":{"width":48,"height":24,"color":"#4cb8de"}}
{"name":"timeline_edit","arguments":{"steps":[{"op":"create","id":1,"path":"/origin","name":"Move","fps":30,"length":60,"mode":"mirror"},{"op":"key","id":1,"path":"/origin","channel":0,"frame":0,"value":80,"interpolation":"smooth"},{"op":"key","id":1,"path":"/origin","channel":0,"frame":60,"value":560,"interpolation":"smooth"}]}}
{"name":"timeline_sample","arguments":{"id":1,"path":"/origin","frame":30}}
```

- `create` 与 `options` 支持 length（帧数 1–1,000,000）、fps（1–240）、name、mode（loop、single、mirror）、wraploop、startpaused、relative。`options` 的 scaleKeys 可按新时长等比例取整。若不同键会合并，整批拒绝。切换相对模式会同步换算键值，保持相对存档基础值的曲线位置。
- `key` 在 channel（从 0 开始）和整数 frame 处新增或修改一个键。新增须给出 value，使用存档单位，旋转以弧度表示。interpolation 有 linear、smooth、step、custom。阶跃写在到达的键上。自定义时指定 back 或 front，例如 `"back":{"x":-0.5,"y":-40,"enabled":true}`。入手柄 x 在 −1 至 0，出手柄在 0 至 1，单位是相邻时间间距的一半，y 是数值偏移。lockangle、locklength 控制手柄联动。未指定插值时保留现有手柄。
- `move` 与 `copy` 需要带符号整数 offset 和 keys，例如 `"keys":[{"frame":12,"channel":0},{"frame":20,"channel":1}]`。`delete` 只需 keys。目标不得覆盖未选键，每个分量至少保留一个键。用 `remove` 删除整条属性动画。
- `paste` 的 keys 数组每项包含目标 `channel` 和 `frame` 以及 `snapshot`。从 `timeline_get` 的 c0、c1 等数组中原样复制一个关键帧对象到 snapshot。可以在删掉源键之后粘贴，保留未知字段和手柄。
- `link` 用 parent 指定同层主轨道路径，如 `/origin`。时长、帧率、循环方式和暂停状态须一致。在子轨道上调用 `unlink` 分离。组合关系会同步写回主、子设置。已有未知关系不会自动拆掉。
- `timeline_seek` 默认精确请求输入的帧号。实测某些帧率下官方 `setFrame` 在整数位置可能返回下一帧的值。可显式选择 stabilize=true 给中间整数帧加 0.0001。查看 timeline.requestedFrame 和 timeline.commandFrame。仅定位这一组动画，不能暂停所有脚本或跳转视频。详见[实测与限制](timeline.md)。


## 编辑 SceneScript

`installation` 指向手选的 Wallpaper Engine 安装目录。MCP 须单独允许读取该目录，单独允许读取 assets 不包含同级的 ui 目录。只解析已知文件名的类型声明和脚本模板。未指定时仍可检查语法、使用本地变量和编写代码。每次检查限制 262,144 个 UTF-16 代码单元。校验和保存不会执行脚本。运行时请只在可信工程上调用原生预览，已有预览返回 `reload-required` 后按需刷新。见[脚本编辑记录](scenescript.md)。

```jsonl
{"name":"scene_new","arguments":{"title":"Sky","width":640,"height":360,"background":"#000000"}}
{"name":"solid_create","arguments":{"width":80,"height":80,"color":"#ff0000"}}
{"name":"script_targets","arguments":{"id":1}}
{"name":"script_check","arguments":{"source":"export function update(v) { return new Vec3(0, 1, 0); }"}}
{"name":"script_edit","arguments":{"id":1,"path":"/color","source":"export function update(v) { return new Vec3(0, 1, 0); }"}}
{"name":"script_get","arguments":{"id":1,"path":"/color"}}
{"name":"script_edit","arguments":{"id":1,"path":"/color","source":null}}
```

## 自动保存与恢复

桌面按 `Ctrl+Shift+O` 查看最近项目与恢复点，`Ctrl+Alt+S` 创建手动备份。CLI 和 MCP 在启动时都关闭本地存储。用 `session` 或同一个 MCP 连接操作，在打开工程前设置一个已存在、仅供自己使用的本地目录。目录内容可能包含原工程的全部素材和本地路径，避免放在项目目录、代码仓库或共享文件夹内。

```powershell
$state = Join-Path $env:LOCALAPPDATA 'WPE-Private-Example'
$null = New-Item -Path $state -ItemType Directory -Force
$requests = @(
    @{name='recovery_configure'; arguments=@{directory=$state; intervalSeconds=120}}
    @{name='scene_new'; arguments=@{title='海风';width=1920;height=1080;background='#254069'}}
    @{name='text_create'; arguments=@{text='第一版'}}
    @{name='recovery_save'; arguments=@{}}
)
$rows = $requests | ForEach-Object { $_ | ConvertTo-Json -Depth 8 -Compress } |
    .\wpe-tools.exe session | ForEach-Object { $_ | ConvertFrom-Json }
$key = $rows[-1].result.key
if (!$key) { throw '创建恢复点失败' }
$target = Join-Path $HOME ('WPE-recovered-' + [guid]::NewGuid().ToString('N'))
@(
    @{name='recovery_configure'; arguments=@{directory=$state; intervalSeconds=0}}
    @{name='recovery_check'; arguments=@{key=$key}}
    @{name='recovery_restore'; arguments=@{key=$key}}
    @{name='project_export'; arguments=@{output=$target;preview=$false}}
) | ConvertTo-Json -Depth 8 | .\wpe-tools.exe run -
```

MCP 中 `directory` 须在可写的 `--root` 下。`--read-root` 可用于读取原工程及引擎资产库。恢复会打开独立副本，旧撤销历史不会随恢复点保存。手动恢复点持续保留，删除需要指定完整键并显式确认。首次备份或资源改变时需容纳全部资源，恢复及检查还需一份临时工作空间。[存储边界与验证](recovery.md)

## 连接 MCP

在支持 stdio 的客户端中指向实际 EXE。下面以 `mcpServers` 配置为例。预先建立可写目录，使用与源样本分开的文件夹。配置格式由客户端决定。

```json
{
  "mcpServers": {
    "wpe": {
      "command": "D:/Apps/WPE/wpe-tools.exe",
      "args": ["mcp", "--root", "D:/WPE/work", "--read-root", "D:/WPE/input"]
    }
  }
}
```

- `--root` 指定可读写目录，省略时使用进程当前目录。相对路径相对于该目录解析。`--read-root` 可重复指定额外的输入目录。请用绝对路径访问附加目录，并让它们与可写目录互不包含。
- 默认禁止 MCP 启动原生预览。**授权后，客户端可通过播放器执行场景脚本或网页代码，网页可能联网，项目也可能播放声音。** 仅对可信本地项目和可信客户端启用。需要时由服务启动者在 `args` 末尾追加 `"--player", "D:/Steam/steamapps/common/wallpaper_engine/wallpaper64.exe"`，替换成实际正在运行的播放器路径。每个进程只能指定一次。客户端在工具调用中传入 `player` 会被拒绝，`--read-root` 也不会授权启动播放器。
- 服务不监听网络端口。客户端初始化后调用 `tools/list` 和 `tools/call`。所有工具返回 JSON 对象，兼容版本还返回 `structuredContent`。工具调用失败时检查 `isError`。[MCP 会话规范](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle) [stdio 传输](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports) [工具接口](https://modelcontextprotocol.io/specification/2025-11-25/server/tools)
- 同一进程中用 `scene_new` 创建文档，或用 `scene_open` 打开已有项目。后续查询和编辑使用当前文档。建议先读取 `scene_tree`、`scene_bindings` 及相关属性，保存前核对 `scene_status`。

例如，客户端完成初始化并打开场景后，可以发送下面的请求。将 `16` 替换为真实图层 ID。CLI 的 `session` 接口直接接收其中的 `params` 对象。

```json
{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"canvas_opacity","arguments":{"id":16,"opacity":0.6}}}
```

MCP 成功时，`result.content[0].text` 是 JSON 文本。使用 2025-06-18 或 2025-11-25 协议时还可直接读取 `result.structuredContent`。工具执行失败会返回 `result.isError: true` 和文本错误信息。协议错误在顶层 `error` 字段中返回，例如会话尚未初始化时的 `-32002`。

## 工具清单

参数后的问号表示可选。对象 ID 为非负整数，使用 `scene_tree` 或 `image_import` 返回的 ID，不能用列表序号替代。额外字段、缺少必填项和类型错误都会导致调用失败。除包操作、新建、打开和关闭文档、独立壁纸工具及其原生取帧、恢复与最近项目的管理操作、`effect_list`、`component_list`、`canvas_guides`、`native_spectrum`、`native_status` 和 `native_stop` 外，均需先打开或创建场景。

### 独立壁纸与视频编辑（12 个）

这组工具与场景共用进程，各自保留当前文档和历史。单独打开视频工程也能使用。桌面入口为 **文件 → 编辑视频工程**（Ctrl+Shift+V）。想叠加场景组件时，仍可用 Ctrl+Alt+V 或 `scene_open` 转成场景图层。

| 工具 | 参数 | 行为 |
| --- | --- | --- |
| `wallpaper_open` | input, type?, discard? | 默认 video 打开本机 MP4、Video 工程目录或 project.json。指定 type=web 读取网页工程目录或 project.json。新 MP4 会生成未保存的独立文档。切换前须保存未提交的修改或显式丢弃 |
| `wallpaper_status` | 无 | 查看工程元数据、用户属性、原片和结果的尺寸、字节数、SHA-256、时长、帧数、音轨、范围与历史 |
| `wallpaper_update` | title?, description?, tags?, values? | 至少提供一项。tags 是字符串数组，values 是已有工程属性键到值的映射。整次更新可一步撤销 |
| `wallpaper_cover` | path? 或 remove? | 选择与扩展名匹配的 PNG、JPG、JPEG、BMP 或 GIF，或传 remove=true 移除。保留导入文件的原字节 |
| `wallpaper_replace` | path | 换用另一份 MP4 并重置范围，导出时沿用原工程相对路径 |
| `wallpaper_trim` | inMs, outMs, audioTrack? | 从原片选取左闭右开区间。音轨 -2 全部保留（默认），-1 静音，0 为第一条。全片及全部音轨恢复原文件 |
| `wallpaper_preview` | view?, timeMs?, maxEdge?, output?, metadataOnly? | 默认 video 读取结果，也可选 source 原片或 cover 封面首帧。时间相对于选中的视频，末尾回退时另报 seekMs。最长边默认 1600，0 保留原尺寸。输出方式与 scene_preview 一致 |
| `wallpaper_undo` / `wallpaper_redo` | 无 | 仅操作独立壁纸文档 |
| `wallpaper_save` | output | 输出到源工程之外的全新目录。导出保留工程内的媒体相对路径，移除原工坊发布标识 |
| `wallpaper_play` | trusted, width?, height?, CLI 另需 player | 仅限已信任的本机项目，要求 trusted=true。可播放声音或执行网页代码。MCP 需服务启动者授权播放器。用 native_status 和 native_frame 读取独立窗口，native_stop 关闭后再编辑 |
| `wallpaper_close` | discard? | 关闭独立壁纸。未保存时需 discard=true 或先另存 |

同一 `wpe-tools.exe session` 的逐行输入示例。替换实际路径，先确保输出目录不存在。

```jsonl
{"name":"wallpaper_open","arguments":{"input":"D:/Input/movie.mp4"}}
{"name":"wallpaper_status","arguments":{}}
{"name":"wallpaper_update","arguments":{"title":"海湾日落","tags":["海岸"],"values":{"schemecolor":"0.11 0.24 0.38"}}}
{"name":"wallpaper_trim","arguments":{"inMs":1000,"outMs":3000,"audioTrack":-1}}
{"name":"wallpaper_preview","arguments":{"timeMs":500,"output":"cut.png"}}
{"name":"wallpaper_save","arguments":{"output":"new-video"}}
{"name":"wallpaper_close","arguments":{}}
```

裁切要求可读取时长、单一视频轨、至多 8 条音轨且没有额外类型轨道。剪辑会重编码，返回的实际时长由帧边界决定。取帧与编码、原生验证和限制详见 [独立壁纸工程](standalone.md)。

### Web 工程（10 个）

`Ctrl+Alt+W` 创建工程，`Ctrl+Shift+W` 选择网页壁纸的 project.json。仅选择专用工程目录，程序会读取入口所在工程中的可支持文件，包括脚本可能动态使用的资源。打开工程、检查引用、语法着色和保存均离线运行，不启动浏览器或执行脚本。Web 与 Video 共用一个独立编辑会话，独立于 Scene。

| 工具 | 参数 | 行为 |
| --- | --- | --- |
| `web_new` | title, discard? | 新建含 HTML、CSS、JS 和主题色绑定的未保存工程 |
| `web_files` | 无 | 列出入口、封面、略过的项目数、相对路径、原字节摘要、编码及文本长度 |
| `web_source` | path, start?, length? | 读取 UTF-8 文本，返回 LF 换行的页面、起点、实际长度、行列及整个文件的 sha256 |
| `web_edit` | path, expectedHash, start, length, text | 从 start 处替换 length 个单位。长度为 0 表示插入。沿用原 BOM 和主要换行，保留修改范围外的字节 |
| `web_add` | path, text? 或 input? | 工程内的新路径。指定文本内容或本机输入文件，二选一 |
| `web_replace` | path, expectedHash, input | 用本机文件替换工程副本中的指定资源 |
| `web_remove` | path, expectedHash | 移除资源。禁止直接删除当前入口或封面 |
| `web_entry` | path | 把现有 HTML 文件设为入口 |
| `web_check` | 无 | 从入口追踪引用、报告语法、缺失、大小写、外链、越界、动态依赖和略过的文件，详见[依赖边界](standalone.md) |
| `web_syntax` | language, text, tokens? | 独立解析 html、css、javascript、json 或 text，不需要打开工程。tokens=true 返回高亮范围，JSON 仅做语法检查 |

`path` 始终指工程内相对路径。`expectedHash` 必须取最新的 `sha256`，防止误改旧页面。索引单位为换行归一化后的 UTF-16 代码单元，起点为 0，行号和列号从 1 开始。每次默认读 65,536，最多读取或写入 262,144 个单位。下一页取返回的 start 加实际 length，避免切开代理对。编辑后重新读取再定位下一次修改。

```json
{"name":"web_new","arguments":{"title":"潮汐"}}
{"name":"web_add","arguments":{"path":"other.html","text":"<!doctype html><html><body>海岸</body></html>"}}
{"name":"web_entry","arguments":{"path":"other.html"}}
{"name":"web_files","arguments":{}}
{"name":"web_source","arguments":{"path":"other.html"}}
{"name":"web_check","arguments":{}}
{"name":"wallpaper_save","arguments":{"output":"my-web"}}
{"name":"wallpaper_open","arguments":{"input":"my-web/project.json","type":"web"}}
```

网页可共用 `wallpaper_update`、`wallpaper_cover`、`wallpaper_preview`（仅 view=cover）、独立撤销重做、关闭和保存。显式授权 `wallpaper_play` 才会执行网页，运行期间请先 `native_stop` 再编辑。未逐一验证的项目请勿交给播放器。静态检查无法拦截任意动态地址或保证代码安全。

### 恢复与最近项目（10 个）

本节十个操作均可加 `type`。默认 `scene`，还可选 `video` 或 `web`。每类独立配置目录、间隔和最近列表。配置独立工程时省略类型会落到场景存储。两个独立类型共用一个编辑窗口，切换类型时须保护当前未保存修改，另一个场景会话不被替换。

独立工程的 `recovery_check` 不接收 `root`，返回文档摘要、资源数以及网页工程的 `references` 统计。恢复后用 `wallpaper_save` 另存。以下请求在同一个连接中执行，`directory` 使用预先建好的独立可写目录。

```jsonl
{"name":"recovery_configure","arguments":{"type":"web","directory":"state","intervalSeconds":120}}
{"name":"web_new","arguments":{"title":"海岸晨光"}}
{"name":"recovery_save","arguments":{"type":"web"}}
{"name":"recovery_list","arguments":{"type":"web"}}
```

将返回的 `key` 与同一 `type` 传给 `recovery_check` 或 `recovery_restore`。实际工程先另存当前修改再切换。

| 工具 | 参数 | 行为 |
| --- | --- | --- |
| `recovery_configure` | `directory, intervalSeconds` | 指定本地父目录。秒数为 5 至 3600，设 0 仅关闭自动写入 |
| `recovery_status` | 无 | 查阅配置、等待保存、正在写入、最后一次键、备份和最近列表错误 |
| `recovery_save` | 无 | 对当前文档创建手动恢复点。先处理遮罩草稿。返回键及资源大小、摘要和复用状态 |
| `recovery_list` | 无 | 返回 `checkpoints`。`active` 表示另一个会话正在使用，`current` 指示当前会话 |
| `recovery_check` | `key, root?` | 校验完整快照，重开并检查依赖。`root` 指向本机资产库。`verified` 说明备份通过校验，仍需查看 `missingAssets` 及 `parseErrors`。`library-unchecked` 表示尚未核对资产库 |
| `recovery_restore` | `key, discard?` | 校验后作为未保存副本打开。放弃当前未保存内容须传 `discard=true` |
| `recovery_remove` | `key, confirm` | 仅在 `confirm=true` 时删除指定恢复点，同时清理没有其他恢复点引用的备份资源。无法撤销 |
| `recent_list` | 无 | 返回 `projects`。按当前权限核对路径，最多 20 项。另传的工程描述文件随包成对记录 |
| `recent_open` | `key, discard?` | 校验后按原打开方式重开。默认类型将 Video 和 MP4 转成 Scene，`type=video` 或 `web` 保留独立类型。未保存内容保护同上 |
| `recent_forget` | `key` | 从列表移出此项，保留磁盘文件 |

### 骨骼与变形网格（8 个）

| 工具名 | 参数 | 用途 |
| --- | --- | --- |
| `rig_source` | id | 检查普通图层，读取有效尺寸、存储尺寸和来源签名 |
| `rig_create` | id、recipe、steps?、expected?、validateOnly? | 建立私有骨架网格并应用可选的初始编辑，整批撤销 |
| `rig_list` | root? | 查看带骨骼模型和纯网格的图层，单列当前无法编辑的模型 |
| `rig_get` | id、root?、recipe?、steps? | 读取绑定矩阵、模型摘要、动作、播放实例和签名 |
| `rig_pose` | id、root?、recipe?、steps?、clip?、frame? | 读取某一帧的骨骼局部变换及关节位置，省略动作时查看绑定姿态 |
| `rig_mesh` | id、root?、recipe?、steps?、clip?、frame?、start?、triangleStart?、limit? | 分页列出顶点、UV、权重与变形后的位置。两个分页起点独立使用，每页上限 2048 |
| `rig_preview` | id、root?、recipe?、steps?、clip?、frame?、bone?、vertex?、weights?、wire?、texture?、joints?、theme?、zoom?、panX?、panY?、width?、height?、output?、metadataOnly? | 静态网格、骨骼与权重图。theme 可选 dark 或 light，默认 800 × 600 |
| `rig_edit` | id、root?、steps、expected?、validateOnly? | 对所选图层应用 1–4096 个步骤。传入签名可防止覆盖已经改变的模型，整批撤销或重做 |

### 音频响应（3 个）

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `audio_list` | id?、root? | 检查场景中的音频声明与可绑定数值目标，不执行脚本 |
| `audio_bind` | id、path、response、expectedHash? | 在已有数值上添加频段响应，传 null 只移除内容未改动的 WPE 响应脚本 |
| `native_spectrum` | listen、bands?、samples?、intervalMs?、player（仅 CLI） | 无需工程，单独读取原生 16、32、64 段的逐帧数据，需要已获同意并显式设置 listen 为 true。MCP 用启动时的播放器路径 |

参阅[频谱、参数和示例](audio.md)。`stereo` 按左右求均值，`average` 读取原生平均缓冲。两者在低分辨率下不一定相等。读取前关闭现有预览。

### 组件与效果栈（13 个）

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `component_list` | root | 无需文档，返回本机可导入的 `components`，包括名称、类型、标题和文件数 |
| `component_add` | root, name | 追加并选中组件，返回 `id`、`name`、`addedFiles`。从列表取名，例如 `snow/1`、`interactive/0`、`cursor-follow`、`audio-bars`、`particle-basic` |
| `particle_templates` | root | 列出能从指定资产目录添加的独立元素模板及其来源 |
| `particle_get` | id, root?, steps? | 读取图层内全部子系统路径、实例和原生依赖，按可选步骤预演 |
| `particle_fields` | id, section, index?, node?, root?, steps? | 查询指定行的参数类型、存档值与可编辑性 |
| `particle_edit` | id, steps, root?, expected? | 提交 1–512 步，返回图层、是否变更、新引用和新增文件数 |
| `particle_update` | id, parameters | 设置单个粒子层的实例参数。size、speed、count、rate、lifetime 取 0–10，alpha 取 0–1，colorn 为三个 0–1 值组成的空格分隔字符串 |
| `component_follow` | id, enabled | 在无位置绑定的根图层开启鼠标位置脚本，或关闭 WPE 创建的跟随绑定 |
| `effect_stack` | id | 返回 effects、particle、follow、canFollow 和工程内遮罩 textures。sources 列出底图和效果输入，effect 为 -1 表示底图。查看 passes 下的 parameters、bindings、ranges、combos、options、masks |
| `effect_batch` | id, steps | 一次提交 1 到 256 个有序的效果修改。每项参数与 `effect_update` 相同，省略 id。任一项不合法则整组不写入。一次撤销整组，原生编辑时只重载一次 |
| `effect_update` | id, index, pass?, parameters?, combos?, visible? | 至少提供一项修改。保留原参数键的大小写和尾随空格。向量传空格分隔的字符串。着色器选项传 options 中对应的数值 |
| `effect_move` | id, index, to | 将指定实例移动到目标序号 |
| `effect_remove` | id, index | 移除该实例并保留共享资源 |
| `effect_audio_source` | id, index, pass?, mode, path? / texture? | external 绑定数据图、本地工程纹理或复用已有纹理。internal 保留覆盖并切换至引擎频谱。clear 解除实例覆盖并返回引擎频谱。每次调用可单独撤销 |
| `effect_mask` | id, index, pass?, slot, path? / texture? / clear? | 三选一。导入本机图片、引用 textures 列出的包内键，或传 clear=true 恢复默认。slot 取自当前通道 masks 列表 |

效果 index、通道 pass 和目标序号 to 从 0 开始。省略 pass 取 0。效果顺序改变后需要重新查询。slot 沿用原生采样器编号，0 保留给输入图像。编辑工具返回图层 id 和 changed。类型错误、越界、未声明的选项、冲突依赖和锁定层会拒绝写入。MCP 的库目录与外部图片需要 `--read-root` 授权。

通过 `native_start` 的 `interactive=true` 打开动态画布，再调用 `native_mode` 传 `mode="edit"`。上述修改和 `effect_add` 成功后自动刷新，使用 `native_status` 检查对齐和过期状态。普通取帧模式仍需重新启动快照，`scene_undo` 和 `scene_redo` 后按需调用 `native_refresh`。

### 创建场景、导入图片和应用效果（4 个）

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `scene_new` | title, width, height, background, discard? | 创建空场景并返回文档状态。标题去除首尾空白后须非空，宽高分别为 16 至 8192 的整数，背景用 `#RRGGBB`。清空选择和历史，初始 `dirty` 为假 |
| `font_check` | root?, id? | 按原顺序检查所有存档文本层或单层，包含隐藏层。返回来源、字形覆盖、后备字体、绑定和排版尺寸 |
| `font_list` | root? | 列出工程、指定引擎目录和已安装的受支持系统别名。相同路径优先使用工程 |
| `text_create` | text, name?, root?, font?, fontPath?, 样式字段 | 添加并选中文本。返回布局、字体来源、缺失字形编码示例、截断和行数 |
| `text_style` | id, text?, name?, root?, font?, fontPath?, 样式字段 | 仅变更传入的值，保留脚本、绑定和未知字段。没有变更时不增加历史 |
| `solid_create` | name?, width?, height?, color?, opacity?, brightness?, copyBackground? | 创建原生纯色层 |
| `compose_create` | 同上 | 创建原生合成层，默认复制背景 |
| `surface_style` | id 及上述可选设置 | 修改已有纯色或合成层 |
| `image_import` | path, name? | 添加并选中图片层。返回 `id`、`name`、包内的 `texture`、`material`、`model` 路径，以及图片 `width`、`height`、初始倍率 `scale` |
| `effect_list` | root | 无需打开场景。返回 `effects`，含模板名、标题和初始化参数。扩展模板按默认值添加，`routes`、`fbos` 显示通道及缓冲，添加后在指定通道修改参数 |
| `effect_program` | id, index? | 查询自定义效果源码、预设及工程 TEX。指定现有自定义效果的索引时返回当前版本 `expected` |
| `effect_build` | id, program, index?, expected?, validateOnly?, trusted? | 检查、新建或修改多通道效果。只检查时不改变文档。动态交互中提交修改必须明确指定 `trusted:true` |
| `effect_add` | id, root, name, parameters? | 为指定图片或文本层追加效果并选中该层，返回图层 `id`、从零起算的效果 `index`、模板 `name`、`effectId`、`passId`、`addedFiles` 和 `parameters` |

例如 `font_check {"id":1293,"root":"D:/.../assets"}`。MCP 的目录必须位于获准的读取范围内。`counts` 按状态统计，`sources` 统计工程、引擎及本机来源，`layers` 给出每层的 `details` 和 `bindings`。未指定资产目录时，找不到的外部字体记为 `library-unset`，指定后仍缺失或不可读的记为 `resource-error`，详见 `fontStatus`。主字体缺字、Qt 实际替代及排版后仍缺字分别见 `missingGlyphs`、`fallbackFamilies` 和 `unresolvedGlyphs`。码点示例每项最多 12 个。脚本生成的未来文字要用原生播放器查看。

文本的 `font` 使用 `font_list` 返回的值。读取引擎字体要同时传 `root`。也可以用 `fontPath` 导入获准嵌入的 TTF 或 OTF，最大 32 MiB。两者互斥。默认系统别名为 `systemfont_arial`。通用颜色 `color` 和 `backgroundColor` 使用 `#RRGGBB`。不透明度 `opacity` 为 0–1，`brightness` 和 `backgroundBrightness` 为 0–16。其他可选字段有 `opaqueBackground`、`pointSize`、`horizontal`（left / center / right）、`vertical`（top / center / bottom）、`letterSpacing`、`lineSpacing`、`paddingX`、`paddingY`、`limitWidth`、`maxWidth`、`limitRows`、`maxRows`、`ellipsis`。旧版单值边距要同时修改 X 和 Y 到相同值。

`image_import.path` 是磁盘文件路径。支持 PNG、JPEG、BMP，按图片内容识别格式。单个输入文件上限 256 MiB，图片宽高各不超过 8192 像素，像素总数不超过 32 × 1024 × 1024。省略图层名时采用去掉最后一个扩展名的文件名。导入后图片居中，较大的图片按比例缩小以适应画布，较小的图片保留原尺寸。模型、材质和 RGBA 贴图会写入场景包，导出后无需原始图片。

效果库的 `root` 每次调用都要传入，建议选择包含 `effects/` 的 `assets` 目录。程序按模板和依赖文件筛选本机可用的效果。使用列表中的名称，例如 `scroll`，传入 `{"speedx":0.3}` 可覆盖单个默认参数。参数值为数值或字符串，向量用空格分隔的字符串，例如 `"1 1"`。未知参数、类型错误、超出模板范围、目标层不支持该效果或依赖路径存在内容冲突时会拒绝添加。相同文件可复用。

`effect_list` 中每个参数都给出名称 `name`、标签 `label` 和默认值 `value`，有范围限制时还会给出 `min`、`max`。`effect_add` 中的 `parameters` 使用名称作为键。省略参数会采用默认值，调用成功后返回最终采用的全部参数值。

图片导入与添加效果各占一次撤销。撤销和重做时，图层、效果、所需资源与贴图索引一同更新，清空失效缓存并保留缓存预算。若撤销移除了当前选中的图层，选择随之清空。失败的调用不写入历史。

MCP 使用与其他文件操作相同的路径限制。位于工作区外的图片目录和模板目录需要在启动服务时分别加入 `--read-root`。给目录授予读取权限后，仍需在工具调用中显式传入 `path` 或 `root`。请使用真实的本地文件和目录，避免符号链接和目录联接。

### 包、场景文档与项目（18 个）

`path` 为 JSON Pointer。指定 ID 时从该对象起算，省略时从场景根起算。斜杠和波浪线在键名中分别编码为 `~1` 和 `~0`。工具返回的文档状态包含 `packageVersion`、`sceneVersion`、`objects`、`roots`、`hasProject`、`controls`、`dirty`、`canUndo`、`canRedo`、`undoCount`、`redoCount`。

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `pkg_list` | input | 包版本 `version`、数据区起点 `dataStart`、有序索引 `entries`，每项含 `path`、`offset` 和 `size` |
| `pkg_extract` | input, entry, output | 只导出指定包内路径，返回目标路径 |
| `pkg_unpack` | input, output | 创建新工作区，返回目录路径 |
| `pkg_pack` | input, output | 从含 `wpe-package.json` 的解包工作区或展开项目目录生成新包，返回目标路径 |
| `scene_open` | input, project?, discard? | 打开 PKG、解包工作区、导出的项目目录或 `project.json`，返回状态。`project` 可显式指定元数据文件，省略时查找同目录的 `project.json` |
| `scene_status` | 无 | 版本、对象和根节点数量、控件数量、是否已修改、撤销重做步数 |
| `scene_tree` | 无 | 根 ID 数组 `roots` 及按原始顺序排列的 `nodes`，节点含子 ID 数组 `children`。根节点无 `parent` 字段 |
| `scene_get` | id?, path? | 返回 `value`。省略路径可读取整个对象或场景，保留原始绑定结构 |
| `scene_resources` | id? | 资源引用边 `edges`、状态计数 `counts` 和解析诊断 `issues`，按需限制到某一层 |
| `scene_controls` | 无 | 读取当前工程的 `general.properties` 控件定义 |
| `property_list` | 无 | 按顺序列出属性键、纯文本标签、原始定义、可编辑状态及快速更新条件 |
| `property_condition` | condition, values? | 在可选的临时值下检查显示条件。返回状态、是否显示、引用键和错误位置，不执行脚本 |
| `property_plan` | steps | 预览定义更改，不提交。返回结构与 `property_list` 相同，含分组和条件继承后的 `visible` |
| `property_design` | steps | 按顺序创建、修改、重排及移除定义，整批一次撤销。操作失败保留重做历史 |
| `property_targets` | id | 列出可以绑定的路径、类型、存档初值、脚本与动画标志，含可用的隐式默认值 |
| `property_bind` | id, path, user | 使用匹配的属性键。开关可用 `{"name":"mode","condition":"day"}`，传 null 解除绑定 |
| `property_values` | values | 成组修改工程默认值。例 `{"values":{"clock":true,"speed":0.2,"tint":"0.3 0.5 1"}}`。各键必须存在，类型匹配且数值在范围内。颜色使用 0 到 1 的 RGB 向量。下拉值来自定义的 options。整组一步撤销 |
| `script_list` | id? | 列出现有脚本的图层、路径、指纹和输入数量 |
| `script_targets` | id | 可编辑的属性路径，含脚本、动画、绑定、锁定及隐式默认值标记 |
| `script_get` | id, path | 读取原始脚本、输入、用户绑定和存档值 |
| `script_check` | source, tokens? | 返回错误、声明、事件和 SHA-256。可选高亮范围。行列从 1 开始，start 从 0 开始，列和偏移按 UTF-16 代码单元计算 |
| `script_find` | source, query, caseSensitive?, wholeWord?, replacement? | 查找字面量并预览全部替换结果，不更改文档 |
| `script_complete` | prefix, source?, installation?, id?, path? | 关键字、本地声明和指定安装目录的原生 API 补全。指定脚本输入需同时给出 id 和 path |
| `script_templates` | installation? | 列出空回调和指定安装目录中的本机脚本模板 |
| `script_watchpoints` | source | 不执行代码，列出可监视的同步导出函数、语句行、返回行和变量名 |
| `script_watch` | id, path, expressions, trusted, player（仅 CLI）, event?, mode?, line?, samples?, intervalMs?, expectedHash? | 在临时工程运行真实脚本。必须 trusted=true，MCP 必须用 --player 启动。最多 4 个变量或点分成员。event 默认 update。mode 为 entry、return（默认，可用 $return）、before（必须指定语句行）。1–60 条，采样间隔 0–1000 ms，合计不超过 12 秒。结果包含 baselines、samples、state 和 complete。使用前阅读[限制](scenescript.md) |
| `script_edit` | id, path, source?, inputs?, expectedHash? | 绑定、替换源码，或修改已有脚本输入的默认值。传入 source 为 null 解除脚本。可选旧指纹防止过时写入。一次撤销 |
| `scene_bindings` | id? | `bindings` 列出默认值、用户控件引用、关联状态、脚本和动画标记 |
| `scene_set` | id?, path, value | 设置已有标量属性或绑定默认值，返回状态 |
| `scene_bind` | id?, path, user | 关联用户控件，或用 null 取消关联。保留其他绑定信息，返回状态 |
| `scene_undo` | 无 | 撤销一步，返回状态 |
| `scene_redo` | 无 | 重做一步，返回状态 |
| `scene_save` | output | 另存到新的 PKG 文件，标记当前状态已保存，保留撤销历史，返回文档状态 |
| `project_export` | output, format?, title?, preview?, markSaved? | 把当前文档导出到新目录。默认 `packed`，也支持 `loose`。默认生成静态封面，保留当前保存标记和撤销历史 |
| `scene_close` | discard? | 关闭当前文档，释放工作区快照和历史，返回 `{"closed":true}` |

[设计属性](phase14.md)时，`property_plan` 和 `property_design` 共用 1–256 条操作。新属性使用固定键和定义，修改只提交要变动的字段。移动的 `to` 从 0 开始。下例可以直接作为工具参数。

```json
{"steps":[
  {"op":"add","key":"sky","definition":{"type":"group","text":"天空"}},
  {"op":"add","key":"mist","definition":{"type":"bool","text":"显示晨雾","value":true}},
  {"op":"add","key":"density","definition":{"type":"slider","text":"浓度","min":0,"max":1,"value":0.65,"condition":"mist.value"}},
  {"op":"edit","key":"density","definition":{"text":"晨雾浓度"}},
  {"op":"move","key":"mist","to":1}
]}
```

可用类型为 `group`、`text`、`bool`、`slider`、`color`、`combo` 和 `textinput`。下拉项附带 `options` 数组，每项有 label 和 value。移除示例为 `{"steps":[{"op":"remove","key":"density"}]}`。先检查 `property_targets`，按精确路径绑定，例如 `{"id":1,"path":"/alpha","user":"density"}`。

修改属性后 `scene_status.requiresProject` 为真，防止误丢元数据，此时 `scene_save` 拒绝只存包。使用 `project_export` 输出完整工程。可选 `markSaved=true` 只在导出成功后设置保存点，保留撤销和重做。已有预览与文档一致时，开关、数值和颜色等符合快速路径的属性会发送到同一窗口，返回 `preview=dispatched`。这一字段表示已发送，画面应另取帧核对。交互窗口中不适用的情况会重载，普通取帧会话收到 `reload-required` 后应重开。见[阶段 13](phase13.md)。

只需要场景包时，调用 `scene_save`，在 `output` 中写明文件名。CLI 和 MCP 不会自动追加 `.pkg`。需要项目目录时，调用 `project_export`，将 `output` 指向新目录，同时生成新的 `project.json`。两种操作都要求上级目录已存在，目标路径尚未创建。

`project_export` 省略 `title` 时，当前会话中新建的场景沿用创建时的标题，打开的已有项目使用新目录名。`preview: false` 可跳过封面。返回的 `output` 是请求中的目录，`project` 为 `project.json`，`entry` 为 `scene.pkg` 或 `scene.json`，另有 `format`、`title`、`preview` 和包内条目数 `files`。参见[两种项目结构、元数据与错误处理](export.md)。

项目导出后仍在编辑源文档。若导出前已有未保存修改，`scene_status` 的 `dirty` 仍为真。同一会话内要新建、切换或关闭文档，先用 `scene_save` 另存新包，或在确认可以放弃当前会话的修改后，向 `scene_new`、`scene_open` 或 `scene_close` 传入 `discard: true`。

### 画布（12 个）

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `canvas_guides` | grid?, thirds?, smart?, snap?, spacing? | 读写会话中的网格、三等分线、智能对齐线、吸附和基础间距。默认 false、false、true、false、64，间距为 4 至 1024 的整数。无参数返回当前设置，作用于 `ui_preview` 和原生编辑视口 |
| `canvas_align` | id?, dx, dy, scale? | 试算一次移动，返回有效 dx、dy，以及命中的 `vertical` 和 `horizontal` 场景坐标。scale 表示每场景像素对应的视图逻辑像素，默认 1，范围 0.001 至 64。不会写文档或生成撤销步骤 |
| `canvas_hits` | x, y, projectDefaults?, root? | 只读检查，由前向后列出未锁定候选及命中依据。boundsOnly 为真表示仅边界，普通点选跳过。工程投影可用于识别平移，root 为手动选择的资产库 |
| `canvas_select` | id 或 x, y，toggle? | 按 ID 或画布坐标选层，命中最上方的非透明像素。默认替换选择，未命中或无参数则清空。toggle 为 true 时加入或移除命中的层，未命中时保留选择 |
| `canvas_selection` | 无 | 返回按选择顺序排列的 `ids` 数组，最后一个 ID 为主选层 |
| `canvas_nudge` | direction, steps? | 按 up、down、left、right 微调整组，每步 1 场景像素，默认 1 步，可传 1 至 1000 的整数。忽略吸附，一次撤销整组。交互视口须处于最新编辑态，移动后自动重载 |
| `canvas_view` | dx?, dy?, factor? | 仅平移或缩放视图，无参数恢复适应窗口。dx、dy 按视口像素计算，向右、向下为正，单轴范围 ±65536。factor 为适应倍率的 0.25 至 4 倍，原生窗口还受尺寸限制。作用于交互视口或静态 `ui_preview`，不改变图层与历史 |
| `canvas_state` | id? | 查询指定层或当前选择，不更改当前选择 |
| `canvas_drag` | id?, dx, dy | 省略 id 移动整组选中项，指定 id 只移动该层。按原分辨率画布像素计，向右、向下为正。自动换算父层变换。启用吸附时以 scale 为 1 计算，动态编辑中的 `native_drag` 使用交互视口的实际比例 |
| `canvas_transform` | id?, x?, y?, scaleX?, scaleY?, rotation? | 设置至少一个绝对值。位置为本地坐标，缩放为倍率，旋转为逆时针角度。一次调用中的变换合并为一步撤销 |
| `canvas_visible` | id?, visible | 设置本层显隐，传布尔值 |
| `canvas_opacity` | id?, opacity | 设置本层不透明度，传 0 到 1 之间的数值，0 表示完全透明 |
| `canvas_text` | id?, text | 修改已有文本层的默认字符串，允许空字符串和换行，保留脚本和绑定 |

选择、查询单层和编辑操作返回一个图层的状态。无选择时，查询当前层或取消选择会返回 `{"selected":false}`。多选时，整组拖动或微调返回主选层的状态。父子层同时选中时，子层继承父层的移动，保留原有本地坐标。变换、显隐、透明度和文字编辑默认只作用于主选层。显式传入 `id` 编辑成功后选中该层。打开新文档会清空选择。查询、选层和平移视角不增加撤销步数。

以下会话示例假设场景包含 7 和 8 两个图层。前三步仅改变选择和观察位置，第四步把选中的图层上移一个场景像素。

```jsonl
{"name":"canvas_select","arguments":{"id":7}}
{"name":"canvas_select","arguments":{"id":8,"toggle":true}}
{"name":"canvas_view","arguments":{"dx":30,"dy":-20}}
{"name":"canvas_nudge","arguments":{"direction":"up"}}
{"name":"scene_undo","arguments":{}}
```

| 状态字段 | 含义 |
| --- | --- |
| `selected`、`id` | 返回有效图层时 `selected` 为真，`id` 为被查询或操作的图层 |
| `x`、`y`、`scaleX`、`scaleY`、`rotation` | 相对父层的本地位置、缩放及旋转角，Y 轴向上。仅编辑二维分量，角度以度数传入，文件中的 Z 轴旋转以弧度存储 |
| `canvasX`、`canvasY`、`corners` | 原分辨率画布中的锚点和四个角坐标，左上角为原点，Y 轴向下。使用 `scene_preview` 缩略图点选前需按宽高比例分别换算 |
| `visible`、`opacity`、`effectiveVisible` | 本层显隐和不透明度，以及计入祖先后是否可见且有效不透明度大于零。实际像素还受遮挡、位置及图像透明区域影响 |
| `text` | 仅文本层返回 |

选择时不能同时传入 ID 和坐标，也不能只传一个坐标。未选层且省略编辑目标、ID 不存在、父层零缩放导致无法反算拖动、变换参数为空、不透明度越界或向非文本层写入文本时，调用会报错。撤销或重做后再调 `canvas_state` 可读取当前选择的最新状态。

### 图层管理（5 个）

以下工具默认使用当前选择，传入 `id` 可操作单个子树。返回 `ids` 表示操作后的选择，`changed` 表示是否实际修改文档。成功变更记一步撤销，已经置顶的图层再次置顶不会增加历史。交互视口需先进入最新编辑态，变更后自动重载。普通取帧会话仍通过 `native_status.stale` 判断是否需要重新开始播放。

| 工具名 | 参数 | 操作 |
| --- | --- | --- |
| `layer_duplicate` | id? | 复制选中子树，分配新 ID，保留原始位置与共享资源，选中新根层 |
| `layer_delete` | id? | 删除选中层及子层并清空选择。锁定或被外部 dependencies 引用时拒绝 |
| `layer_group` | name? | 至少两个同父层的选中根节点编组。组名最长 256 个字符，省略时为「组」。返回新组 ID |
| `layer_lock` | id?, locked | true 锁定，false 解锁。锁定从父层继承，解锁父层后子层自身的锁仍有效 |
| `layer_order` | id?, direction | up、down 向前或向后移动一个绘制位置，front 置顶、back 置底。子树随选中项一起移动 |

`scene_tree` 和 `canvas_state` 的 `locked` 计入所有祖先。锁定图层可通过 ID 或树选择并复制。画布点选跳过锁定层。复制不会更改脚本里的数字或名称，删除不会扫描脚本字符串中的引用。

### 图层资产（2 个）

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `asset_list` | id?, root? | 省略 ID 时检查整个场景。返回 `layers`、`links`、`counts`、`issues`、`libraryEnabled`。每层列出特征 `kinds` 、脚本位置 `scriptPointers` 和读取光标的脚本位置 `cursorPointers` |
| `media_replace` | id, path | 单层替换 PNG、JPEG、BMP、MP4 或 Video 工程。保留变换和其他共享引用，返回原模型、新模型、材质、贴图、像素尺寸和媒体类型。已有骨骼仅允许换静态图片，保留网格、权重、动作与原选框，返回 preservedRig=true |
| `asset_check` | id?, root? | 在 `asset_list` 基础上返回 `missingAssets`，含路径、分类、格式、所有受影响层 ID、锁定层 ID、能否补入和原因。仅查单层时仍列出所有共用者 |
| `asset_restore` | target, path, root | 指定 `asset_check` 返回的包内缺失路径、用户选择的输入文件和引擎资产目录。重新检查后仅新增文件，不改引用。可撤销 |
| `asset_extract` | id, output, root? | 导出一层的 `asset.json` 和 `files/`，返回 `id`、实际文件数 `files`、资源字节数 `bytes`、来源计数 `counts` 和诊断 `issues` |

外部资产目录默认关闭。每次需要查找外部文件时，把 `root` 指向包含 `materials`、`models` 等子目录的本地 `assets` 文件夹，也可指定其上级 `wallpaper_engine` 目录。若该目录在 MCP 工作区之外，请通过 `--read-root` 授予读取权限。工具参数 `root` 只在当前调用内生效，MCP 的 `--root` 仍决定可写目录。

修复接受对应扩展名的 TTF／OTF（32 MiB 以内）、可解码的 TEX（256 MiB 以内）或可导入的静态图片，另支持基本结构检查通过的模型、材质、效果、粒子和相机路径 JSON（16 MiB 以内）。初步检查不保证原生着色器、脚本和递归依赖可用。请使用可信文件。MCP 的 `path` 与 `root` 需要在授权目录内，`target` 使用包内相对路径。

同路径优先使用包内文件。`asset_extract` 只复制 `package` 和 `engine` 两类可读文件，`missing` 和 `runtime` 仍保留在清单中。遇到 `blocked` 引用、路径冲突、输出目录已存在或提取资源超过 4 GiB 时会拒绝提取。外部库仅用于资产查找和单层提取。`project_export` 不会将库文件补入项目。详见[资产说明](assets.md)。

### 贴图、预览和缓存（12 个）

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `tex_list` | 无 | 返回 `entries`，每项含包内路径 `entry` 和字节数 `bytes`，不解码 |
| `tex_info` | entry | 只查头部、实际尺寸、存储尺寸、格式、标记、页面和图集帧数 |
| `tex_preview` | entry, frame?, timeMs?, maxEdge?, output?, metadataOnly? | 解码单张 TEX，返回图像和帧信息 |
| `layer_preview` | id, frame?, timeMs?, maxEdge?, output?, metadataOnly?, root? | 返回变换前的基础图像、纯色填充或按可用字体排版的文本，附资源信息和诊断 |
| `video_import` | path, name? | 将独立 MP4、Video 工程目录或其 project.json 作为可撤销视频层添加，居中并按需缩小，保留源文件所有字节 |
| `scene_projection` | root? | 对照保存坐标与投影坐标，列出应用的相机、路径条数、已识别和未执行的脚本定位。缺失的用户引用单独列出 |
| `camera_path_get` | id?, root?, steps? | 读取外部路径、队列、只读原因和版本 |
| `camera_path_sample` | index, frame, id?, root?, steps? | 只读取得指定片段的 X、Y、缩放和秒数 |
| `camera_path_edit` | steps, id?, root?, expected?, validateOnly? | 添加相机或修改片段与关键帧，整批可撤销 |
| `camera_edit` | id?, x?, y?, zoom?, fov?, visible? | 省略 id 新建二维相机，指定 id 编辑。偏移 X、Y 同时设置，缩放 0.01–100，视场角 1–179 度，保护脚本、绑定和锁定字段 |
| `scene_preview` | maxEdge?, output?, metadataOnly?, root?, projectDefaults? | 按当前文档默认值静态合成，返回 `drawn`、`textures`、`texts`、`hidden`、`failed` 等计数和诊断 `issues` |
| `ui_preview` | layout?, theme?, width?, height?, output?, metadataOnly? | 在隐藏的 Qt 窗口绘制当前场景、选择和完整界面，返回界面 PNG、布局、主题和像素比 |
| `cache_status` | 无 | 按字节返回预算 `limitBytes` 和用量 `usedBytes`，另含 `images`、`headers`、`hits`、`misses`、`evictions`、`bypassed` 计数 |
| `cache_set` | limitMiB | 设定 0 至 2048 MiB 的预算，立即淘汰超额图片，返回新状态 |
| `cache_clear` | 无 | 清除当前会话的图片和头部缓存并返回状态，保留累计计数 |

### 原生播放器预览（12 个）

**仅打开可信本地场景。** `native_start` 会把当前文档连同未保存的修改写入临时项目，交给 Windows 上已经运行的 Wallpaper Engine 播放。场景脚本可执行，声音也可能播放。请先手动启动对应的播放器，并确认 `wpe-capture.exe` 与 `wpe-tools.exe` 在同一目录。只查看静态合成时使用 `scene_preview`。

| 工具名 | 参数 | 返回或行为 |
| --- | --- | --- |
| `native_start` | CLI 必填 `player`，MCP 禁止 `player`。两者均支持 `width?`、`height?`、`interactive?` | 为当前场景创建独立预览窗口，返回 `active`、`windowName`、`source` 和已取帧数 `frame`。重复启动会替换本会话的预览。默认 640 × 360，宽 320 至 1920，高 180 至 1080，均为整数 |
| `native_status` | 无 | `active` 表示预览是否仍在运行。`stale` 表示活动预览所用场景与当前编辑内容是否不同 |
| `native_focus` | 无 | 请求将本会话正在播放的预览窗口移到前台，便于直接点击。返回 `active`、`windowName` 和布尔值 `foreground`。未播放时调用会报错 |
| `native_frame` | timeoutMs?, output?, metadataOnly? | 获取活动窗口的新帧。等待上限为 100 至 30000 整数毫秒，默认 10000。支持内联 PNG、写入新文件或只返回元数据 |
| `native_mode` | mode | `interact` 直接操作壁纸，`edit` 在动态画面上编辑图层。返回视口状态 |
| `native_zoom` | factor?, x?, y? | 空对象恢复适应窗口。指定相对倍率 0.25 至 4，锚点为视口左上角起算的物理像素整数，x 和 y 须成对出现。返回实际倍率和裁剪范围 |
| `native_click` | x?, y?, candidate?, toggle?, timeoutMs? | 编辑时传 x、y 选层，candidate 可指定当前命中列表中的 ID，toggle 为 true 时增减选择，返回图层状态或 `selected: false`。交互时读取最近一次真实左键点击 |
| `native_drag` | dx?, dy?, timeoutMs? | 编辑时传 dx、dy 移动整组选中项并重载原生画面，返回窗口、视口和 `layer`。交互时读取最近一次真实拖拽 |
| `native_pick` | x, y | 以场景像素试选，不改变选择。返回 source、dx、dy 和命中时的 id。frame 表示原生帧的平移或仿射估计，project-defaults 表示工程投影，document 表示文档命中，none 表示无命中。candidates 保留遮挡备选，agreement 为有效采样中颜色接近的比例，limited 标记搜索预算用尽。等待视口对齐后使用 |
| `native_transform` | scaleX?, scaleY?, rotation? | 编辑模式中选中一个可编辑层后至少传一项。设定本地绝对倍率和角度，逆时针为正。重载后返回 layer、原生窗口及视口状态 |
| `native_refresh` | 无 | 重新用当前文档建立原生快照，保留模式和视口。返回新窗口状态 |
| `native_stop` | 无 | 关闭本会话的预览窗口并清理临时项目，成功时返回 `active: false`。可重复调用 |

下面的 PowerShell 示例在一次 CLI 会话内打开项目、取一帧并关闭预览。替换播放器和场景的实际路径，并为图片选择尚未使用的文件名。

```powershell
$player = (Resolve-Path 'D:\Steam\steamapps\common\wallpaper_engine\wallpaper64.exe').Path
$scene = (Resolve-Path '.\input\scene.pkg').Path
$calls = @(
    @{ name = 'scene_open'; arguments = @{ input = $scene } }
    @{ name = 'native_start'; arguments = @{ player = $player; width = 960; height = 540 } }
    @{ name = 'native_status' }
    @{ name = 'native_frame'; arguments = @{ timeoutMs = 15000; output = 'frame.png' } }
    @{ name = 'native_stop' }
)
$calls | ConvertTo-Json -Depth 5 | .\wpe-tools.exe run -
```

CLI 的 `player` 必须是本地 `wallpaper64.exe` 或 `wallpaper32.exe` 的完整路径。MCP 只使用服务启动时通过 `--player` 指定的播放器，临时项目和 `output` 均受 `--root` 限制。请让可写目录位于输入项目和展开工作区之外。MCP 中已授权播放器并打开场景后，可按以下顺序调用。

```json
{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"native_start","arguments":{}}}
{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"native_frame","arguments":{"metadataOnly":true}}}
{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"native_stop","arguments":{}}}
```

### 在工具会话中使用交互画布

默认 `interactive` 为 false，此时只创建原生窗口，仍可用 `native_focus` 请求激活。模式切换、缩放、点击、拖动、试选、变换和刷新需要在同一 CLI session 或 MCP 会话中显式设置 `interactive: true`。画布由本进程创建，客户端不能指定 HWND。启动后等待 `native_status.viewport.aligned` 为 true，再核对模式和可用输入。关闭画布会结束本次播放。

- `viewport.direct` 为 true 时，真实鼠标操作直接进入播放器。计数器 `clicks`、`drags` 和最近一次事件只涉及命中本会话原生窗口的左键，坐标为播放器窗口客户区物理像素。两个操作都不向系统注入输入。无参数或 `timeoutMs: 0` 读取最近一次事件。1 至 30000 整数毫秒等待下一次事件。返回 `observed`、`count`、`direct` 和 `event`，未观察到事件时最后一项为 null。交互模式拒绝坐标参数。窗口未激活时应先选择对应 Qt 窗口。
- `viewport.wheel` 表示已注册画布滚轮或启用编辑模式。按住右键拖动来平移，滚轮上下平移，`Alt+滚轮` 左右平移，`Ctrl+滚轮` 锚定指针缩放。倍率 `zoom` 以适应画布为 1，受最长边 3072 和最小尺寸限制。默认锚点在可见内容中央。`client` 与 `visible` 分别是相对视口的原生内容矩形与可见交集。取帧和导出 PNG 使用原生客户区尺寸，不包含编辑轮廓。
- `native_pick` 的顶层和各候选中，`dx`、`dy` 是图层锚点相对存档的位移。非平移变换另含 `matrix = [m11,m12,m21,m22,tx,ty]`，存档场景点 (x,y) 对应画面点 (m11 x + m21 y + tx, m12 x + m22 y + ty)。矩阵已含平移，不要再叠加锚点位移。`occluded` 记录匹配时排除的遮挡采样点数，零时省略。帧估计只对本次取样有效。
- 编辑模式下，点击和位移均以原场景像素计，原点为左上角，向右、向下为正。可用 `canvas_select` 按 ID 选择。原生点选先比对脚本位置层的图像特征，无法确认时按静态布局和透明度遮罩命中。`native_click` 返回文档坐标，临时偏移见 `native_pick`。编辑模式拒绝 `timeoutMs`。每次移动记一个撤销步骤，重载后需等待新帧。若播放器重载失败，已提交的编辑可用 `scene_undo` 撤销。后台错误由 `native_status.interactionError` 报告。
- 下面使用 CLI session 格式，先打开可信场景，播放器路径需替换为本机值。MCP 调用用相同的名称与参数，删除 `player`。示例假设中央有可选图层，未命中时先按 ID 选择。

```jsonl
{"name":"native_start","arguments":{"player":"D:/Steam/steamapps/common/wallpaper_engine/wallpaper64.exe","interactive":true}}
{"name":"native_status","arguments":{}}
{"name":"native_zoom","arguments":{"factor":1.2}}
{"name":"native_mode","arguments":{"mode":"edit"}}
{"name":"native_click","arguments":{"x":960,"y":540}}
{"name":"native_drag","arguments":{"dx":20,"dy":-10}}
{"name":"scene_undo","arguments":{}}
{"name":"native_refresh","arguments":{}}
{"name":"native_stop","arguments":{}}
```

帧元数据包括取帧序号 `frame`、以 100 纳秒为单位的 `timestamp100ns`、尺寸 `width` 和 `height`、捕获数据校验值 `sourceHash` 和校验结果 `sourceMatch`。`rgbaSha256` 对转换后的 RGBA8 像素计算。`sourceMatch` 校验传输中的帧数据，不能用来判断文档是否有更新。

使用普通场景工具编辑后，预览继续播放启动时的快照。`native_status` 返回 `stale: true` 时，交互画布可调用 `native_refresh`，普通窗口则重新调用 `native_start`。过期检查同时比较场景和资源版本，撤销到原快照状态会清除过期标记。选层、另存和导出不会刷新预览。成功新建、切换或关闭文档会清理旧预览。播放器未运行、平台不支持、窗口已关闭或取帧超时都会返回错误，工具不会用静态图代替原生帧。清理失败时可再次调用 `native_stop`。

### 预览参数和错误

- `ui_preview` 的 `layout` 可选 `studio` 或 `classic`，`theme` 可选 `dark`、`light`、`system`。默认工作室深色，1280 × 820 逻辑像素。宽 700 至 2560，高 480 至 1600。返回 `resolvedTheme` 及 `devicePixelRatio`。先用 `canvas_select` 选层即可在截图查看选择。此工具只绘制当前工具进程自己的控件，不截取桌面，不改动桌面应用的设置。需要无选框的场景画面请用 `scene_preview`。

- `entry` 使用 `tex_list` 返回的精确包内路径。图集的 `frame` 从 0 起算，最大为 65535，且应小于 `tex_info` 给出的帧数 `frames`。视频的 `timeMs` 为 0 至 2147483647 的整数毫秒。两者默认均为 0，表示首帧。越界的帧或不适用于对应格式的非零参数会报错。
- `maxEdge` 默认 1600，取值 0 至 32768。0 表示原尺寸，正数只缩小不放大。`width`、`height` 为原始预览尺寸，`renderWidth`、`renderHeight` 为结果尺寸。`rgbaSha256` 按实际结果从上到下、从左到右的非预乘 RGBA8 字节计算。
- 默认 CLI 返回 `pngBase64`，MCP 通过独立的 `image/png` 内容块返回同一张 PNG，元数据另以文本和兼容版本的结构化字段返回。使用 `output` 可写入新的 PNG 文件，使用 `metadataOnly: true` 可只取尺寸、摘要及诊断。两者互斥。仅需读取头部时使用 `tex_info`。
- 单图解码、读取或输出失败不会更改场景及撤销历史。合成中遇到问题时继续绘制可用图层，查看 `issues` 中的 `id`、`code`、可选 `detail`，以及 `failed` 计数。引擎内置图层和特效限制单独列出。预览可能改变缓存计数。

## 编辑与资源边界

- `scene_set` 只编辑已有字段，`value` 需匹配原有字符串、数值或布尔类型。省略 `id` 时仅能编辑 `/general` 或 `/camera` 下的属性。画布工具可为图层补入缺少的位置、缩放、角度、显隐和不透明度字段。
- 编辑位置时传入类似 `{"id":16,"path":"/origin","value":"1921 1080 0"}` 的参数。坐标是空格分隔的字符串。编辑绑定显隐时传入 `{"id":16,"path":"/visible","value":false}`。工具定位并替换默认值，不能直接改写 `/visible/script` 等绑定元数据。
- 新建或改绑用户控件时，先通过 `scene_controls` 检查控件名和类型。可以传入 `{"id":16,"path":"/visible","user":"enabled"}`，也可把 user 指定为 `{"name":"mode","condition":"value == 1"}`。控件必须存在。文档编辑和静态预览不求值条件、不执行脚本或动画，也不自动推断控件与字段在运行时是否兼容。原生预览由播放器执行场景逻辑。
- 未加载工程描述时，控件引用标为 `noProject`。已加载但缺少对应控件时标为 `missing`。引用存在时标为 `resolved`。资源图中 `local` 表示精确匹配包内路径，`external` 根据常见引擎路径前缀推断，`unresolved` 表示未匹配。图中的路径不会用来打开包外文件。
- 打开解包工作区或展开项目时，程序根据清单创建临时快照。会话中对场景的修改只写入另存或导出的副本。外部程序修改了源目录中的文件后，需重开目录才能看到变化。
- 路径不存在、类型不符、改动 ID 或父级、空撤销栈、已有输出文件都会报错。CLI 直接调用或批处理失败时退出码为 1。文档处理上限为 32 MiB，单份依赖 JSON 的解析上限为 16 MiB。
