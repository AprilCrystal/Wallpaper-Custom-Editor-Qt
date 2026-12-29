# 图层资产与依赖

在画布中选中图层，打开属性面板的「图层资产」。在「引用」页查找粒子、材质、贴图或着色器，在「诊断」页检查缺失文件和解析问题。选择「提取到新目录」可保存当前图层及找到的文件。输出目录的上级必须已经存在。

默认只查本包。程序不搜索安装目录，不读取注册表来猜测库路径。需要补充资源时，在「资源 → 添加 Wallpaper 资产目录…」手动选择 `wallpaper_engine`（读取其 `assets` 子目录），也可直接指定一个已有的本地资产目录，其中可以有 `particles/`、`materials/` 等子目录。桌面端记住你选定的路径，可在同一菜单清除。程序只沿已知引用查找文件，同名资源优先使用包内版本。无需指定库也可检查脚本位置和提取包内资源。

## CLI 与 MCP

在 PowerShell 7 中，下面的例子找出第一层带有粒子、光标位置读取或音频条标记的图层，列出它的引用并导出。请先把输入路径换成自己的包。

```powershell
$pkg = 'D:\samples\scene.pkg'
$report = .\wpe-tools.exe --open $pkg asset_list | ConvertFrom-Json
$layer = $report.layers | Where-Object {
    $_.kinds -contains 'particle' -or $_.kinds -contains 'cursorPosition' -or $_.kinds -contains 'audioBars'
} | Select-Object -First 1
if ($null -eq $layer) { throw '这个包未找到以上类型的图层' }

$selection = @{ id = $layer.id } | ConvertTo-Json -Compress
$details = .\wpe-tools.exe --open $pkg asset_list $selection | ConvertFrom-Json
$details.links | Format-Table source, kind, path, from
$export = @{ id = $layer.id; output = (Join-Path $HOME "layer-$($layer.id)") } | ConvertTo-Json -Compress
.\wpe-tools.exe --open $pkg asset_extract $export
```

两个操作均可通过 [MCP 或 CLI 会话](tools.md) 调用。在同一会话中先 `scene_open`，随后可用下列参数。

| 工具 | 参数 | 结果 |
| --- | --- | --- |
| `asset_list` | 可选整数 `id`、可选目录 `root` | 省略 ID 时列出整个场景。返回 `layers`、`links`、`counts`、`issues`、`libraryEnabled` |
| `asset_extract` | 整数 `id`、新目录 `output`、可选目录 `root` | 返回 `id`、实际复制的文件数 `files`、总字节数 `bytes`、`counts` 和 `issues` |

可选的 `root` 仅对当次调用生效。要在查询和提取时都使用指定目录，分别传入相同的 `root`。MCP 服务的 `--root` 和 `--read-root` 限定可访问范围，不会自动把目录当作资产库。下例展示一次显式指定目录的调用，ID 和目录需换成实际值。

```json
{"name":"asset_extract","arguments":{"id":17,"root":"D:/samples/library","output":"layer-17"}}
```

## 如何读清单

- `asset.json` 的 `format` 为 `wpe-asset-1`。`object` 保留当前图层，包括未保存的修改、绑定、内嵌脚本和原始引用。`files/` 按相对路径保存文件，每个路径只复制一次。清单不包含整个工程，不能直接作为可运行壁纸。
- `links` 中每条记录的 `from` 指向引用方，`path` 是目标，`kind` 是引用类型。场景直接引用带有图层 `id`。共享 JSON 只展开一次，沿相同路径可找到间接依赖。解析覆盖图像、模型、字体、声音、路径、特效及其通道、子粒子、材质、骨骼、着色器、贴图和显式 `dependencies`。
- `counts.package`、`engine`、`runtime`、`missing`、`blocked` 按引用次数统计。`engine` 仅表示在手动指定目录中命中。`runtime` 包含 `_rt_` 渲染目标和 `systemfont_` 系统字体别名。缺失和运行时引用保留在清单中，跳过复制。缺失的 PNG 或 `.tex-json` 编辑源若在包内有同路径同名的 TEX，`compiledTexture` 会注明对应的文件。资源 JSON 读取或解析失败会记录到 `issues`，其下游依赖可能不完整。
- `layers[].scriptPointers` 是相对图层的 JSON Pointer，可用 `scene_get` 查看。`cursorPosition` 识别 `input.cursorWorldPosition`，`cursorPointers` 列出所在的脚本路径。`cursorOrigin` 标记在 `/origin/script` 中读取光标的情况，便于区别只用光标控制显隐的脚本。`mouse` 还检查鼠标回调和效果文件名。`audio` 检查音频缓冲调用、音频参数和效果文件名，`audioBars` 识别文件名中的音频条标记。脚本注释也可能命中。只作静态分析，不运行脚本、模拟粒子或采集鼠标和音频。
- 外部库只读取已知目录下允许的数据格式，包括 JSON、TEX、着色器、字体和模型文件。拒绝越界、符号链接、目录联接和已存在的输出。`blocked` 非零时停止提取。资源 JSON 每份上限 16 MiB，合计 128 MiB，最多处理 100,000 条引用，每次导出的文件合计上限 4 GiB。

## 验证

[逐包匿名统计](asset-validation.json) 覆盖 31 个包、1,229 层、837 处效果和 1,205 个脚本字段。包内命中 4,753 条引用，25 条属于运行时别名，另有 1,353 条在包内未找到。119 层含粒子，56 层有鼠标相关标记，其中 10 层读取光标位置，9 层在位置脚本中读取。347 层有音频相关标记，其中 34 层命中音频条。各类标记可以重叠。

逐包遍历全部图层，按每包存在的特征抽取代表层，重复选中同一层时只提取一次。CLI 与 MCP 分别对同一组 113 层、510 个文件、144,536,204 字节作比对。数字按单个接口统计。验证检查原始包索引、脚本位置、粒子和效果引用、输出清单、文件字节及文档修改状态。31 个包均未使用外部库。手动指定库另用合成数据测试。

```powershell
python -B tools/verify_assets.py build/phase4/wpe-tools.exe D:/samples --report docs/asset-validation.json
```

验证脚本复用 `verify_textures.py` 的会话接口，需安装 Pillow 和 PyAV。工作目录位于项目的 `build/asset-validation/`，临时提取文件随测试结束清理。
