# WPE 0.5 · 项目导出与重开

要把当前编辑结果带到另一台电脑，选择**文件 → 导出项目…**（`Ctrl+Shift+E`），然后复制整个新目录。在 WPE 中打开其中的 `project.json` 即可继续编辑。只需要一份新场景包时，用 `Ctrl+S`。

## 在窗口中导出

1. 按 `Ctrl+O` 打开 `.pkg` 或已有项目的 `project.json`。工作室和经典布局的操作相同。
2. 完成[画布编辑](canvas.md)。若文本框还有草稿，点击「应用」或在文本框里按 `Ctrl+Enter`。导出遇到未应用的文本时会提示并保留草稿。
3. 按 `Ctrl+Shift+E`。默认选「打包项目」。若想直接查看或修改 `scene.json` 和资源文件，改选「展开项目」。
4. 点击「选择上级…」，选一个已有文件夹，再修改自动填入的新目录名。也可以直接输入新目录的完整路径。**目标目录必须尚未创建**，父目录必须存在。标题留空时使用新目录名。
5. 默认勾选「从完整场景生成封面 preview.png」。点击「导出」，在窗口底部查看结果。要核对导出的副本，可另开一个 WPE 窗口，拖入新目录里的 `project.json`。

导出会写入当前文档中已应用的修改。原窗口仍在编辑源文档，选择、未保存标记、撤销和重做历史都保留。若导出前窗口标题带有星号，导出后仍会显示星号。**关闭时出现未保存提示并不表示导出失败。**

| 用途 | 窗口 | CLI / MCP | 成功后的状态 |
| --- | --- | --- | --- |
| 创建新项目目录 | `Ctrl+Shift+E` | `project_export` | 保存标记不变，副本含新的项目描述 |
| 单独另存新包 | `Ctrl+S` | `scene_save` | 将当前版本标为已保存，仍可撤销。窗口会先应用文本草稿 |
| 导出当前预览图 | `Ctrl+Shift+S` | 按画面选择 `scene_preview`、`layer_preview` 或 `tex_preview`，传入 `output` | 只写 PNG，保存标记不变 |

## 两种项目结构

`packed` 把当前的 `scene.json` 和原包资源放进 `scene.pkg`。包版本、条目顺序及其他条目的内容保留。

```text
山湖日落/
├─ project.json
├─ scene.pkg
└─ preview.png          可选
```

`loose` 按包内相对路径展开文件。下例中的资源子目录随原包内容而变。

```text
山湖日落-展开/
├─ project.json
├─ wpe-package.json
├─ scene.json
├─ materials/
├─ models/
└─ preview.png          可选
```

**保留展开项目里的 `wpe-package.json`。** 它记录 `format`、原包版本 `version` 以及有序路径列表 `entries`。`pkg_pack` 和「打开项目」均按清单读取资源。新增文件不会自动纳入清单，删除或改名清单中的文件会导致重开或打包失败。

| 清单的 `format` | 来源 | `entries` 路径起点 | 场景文件 |
| --- | --- | --- | --- |
| `wpe-scene-1` | `project_export` 的 `loose` 模式 | 项目根目录 | `scene.json` |
| `wpe-pkg-1` | [`pkg_unpack` 解包工作区](pkg-cli.md) | 工作区的 `files/` 子目录 | `files/scene.json` |

打开项目目录或 `project.json` 时，WPE 优先读取同目录的 `wpe-package.json`。有清单时，先按清单创建临时包快照。没有清单时，按打包项目查找同目录的 `scene.pkg`。程序不会根据项目描述里的 `file` 或 `preview` 去打开任意路径。单独的 `scene.json` 无法作为项目入口。若在外部改动了展开文件，需重开项目才能读到这些变化。

## 项目元数据与封面

两种导出方式都会重建 `project.json`。它与包内 `scene.json` 分开保存。

| 字段 | 导出规则 |
| --- | --- |
| `type`、`file` | 固定为 `scene` 和 `scene.json`。打包项目的 `scene.json` 位于 `scene.pkg` 内 |
| `title` | 使用本次填写的标题，省略或传空字符串时使用输出目录名 |
| `general` | 保留原有设置和控件。新建场景或缺少控件表时写入 `"properties": {}`。已有字段类型异常时停止导出并提示错误 |
| `version`、`contentrating`、`ratingsex`、`ratingviolence`、`tags` | 原项目中存在时保留 |
| `preview` | 生成封面时写入 `preview.png`。关闭封面时省略字段和图片 |
| 其他顶层字段 | 省略，包括原作品的发布标识、原描述及其他自定义顶层字段 |

若输入只有 PKG，程序无法从中恢复外层项目的控件定义。场景内已有绑定仍保留。可将对应的 `project.json` 放在输入包旁，或在 `scene_open` 时用 `project` 指定元数据文件。导出不会扫描源目录复制其他文件，也不会把[手动指定的资产库](assets.md)合并进项目。场景中的外部引用仍需对应资源。

封面由完整场景重新静态合成，最长边不超过 512 像素。当前选中的图层、单张 TEX、画布缩放和选框都不会改变封面范围。脚本、粒子和音频响应等动态行为不会运行。部分资源无法绘制时，封面可能只包含可绘制的图层。可先用 `Ctrl+D` 或 `scene_preview` 的 `issues` 查看诊断。

## PowerShell 示例

在 `wpe-tools.exe` 所在目录打开 PowerShell 7。把 `$source` 改为实际输入路径。下面在同一会话中从一个包导出两种项目，第二个项目不生成封面。

```powershell
$source = (Resolve-Path '.\input\scene.pkg').Path
$packed = Join-Path $HOME '山湖日落'
$loose = Join-Path $HOME '山湖日落-展开'
$calls = @(
    @{ name = 'scene_open'; arguments = @{ input = $source } }
    @{ name = 'project_export'; arguments = @{ output = $packed } }
    @{ name = 'project_export'; arguments = @{
        output = $loose
        format = 'loose'
        title = '山湖日落'
        preview = $false
    } }
)
$calls | ConvertTo-Json -Depth 6 | .\wpe-tools.exe run -
```

导出成功后，用新进程打开副本，检查 `hasProject`、`objects` 和 `controls`。以下两条命令分别演示文件和目录两种入口。

```powershell
.\wpe-tools.exe --open (Join-Path $packed 'project.json') scene_status
.\wpe-tools.exe --open $loose scene_status
```

若已在外部修改展开目录里的文件，可在 `wpe-pkg.exe` 所在目录运行下面的命令，按清单生成一个新包。`project.json`、`wpe-package.json` 和封面留在项目目录中。

```powershell
.\wpe-pkg.exe pack $loose (Join-Path $HOME '山湖日落-新版.pkg')
```

## MCP 示例

按[工具参考](tools.md)启动服务并完成初始化。以下两条请求分别打开只读输入目录中的场景包、导出到 `--root` 下的 `sunset` 新目录。示例假定 `D:/WPE/input` 已通过 `--read-root` 授予读取权限。每次调用后先检查 `result.isError`。

```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"scene_open","arguments":{"input":"D:/WPE/input/scene.pkg"}}}
```

```json
{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"project_export","arguments":{"output":"sunset","format":"packed","title":"山湖日落","preview":true}}}
```

`project_export` 只有 `output` 必填。成功结果中，`project` 为 `project.json`，`entry` 为 `scene.pkg` 或 `scene.json`，两者都相对于 `output`。`files` 统计原包条目数，`preview` 表示是否生成封面。CLI 的 `session` 接口直接接收每条请求的 `params` 对象。

在同一会话中还可以另存一个独立的包。`scene_save` 返回更新后的文档状态，成功时 `dirty` 为 `false`。

```json
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"scene_save","arguments":{"output":"sunset-copy.pkg"}}}
```

## 路径限制和常见问题

导出先在目标的上级目录内写临时文件夹，完成后再改名。程序拒绝覆盖、符号链接、目录联接、越界条目和冲突路径。打开项目目录、`project.json` 或工作区后，导出位置必须在该输入目录之外。MCP 的输出还须位于 `--root` 内。

| 现象或报错 | 处理方法 |
| --- | --- |
| 「该路径已存在」或 `Destination already exists` | 更换目标名称。已存在的空目录也不能使用 |
| `Missing or linked directory` 或 `Path outside permitted roots` | 检查上级目录已创建且没有链接。MCP 额外输入目录用 `--read-root` 授权，输出只能写到 `--root` |
| `Cannot export inside the input project or workspace` | 选择源项目或工作区的同级目录作为新项目 |
| `Expected a non-blank project title` | 在工具调用中省略 `title`，或传入不含控制字符的有效标题。仅含空格的字符串会被拒绝 |
| `Reserved project path` | 包内条目的首段与 `project.json`、`preview.png`、`scene.pkg` 或 `wpe-package.json` 冲突。两种格式均拒绝这些名称。可先用 `pkg_list` 查明条目，或用 `scene_save` 单独保存包 |
| 找不到 `scene.pkg` 或 `Unsupported workspace format` | 检查打包项目的包名、展开项目的清单和完整目录结构。重开时选择 `project.json` |
| `Unsaved changes` | 导出不会清除修改标记。另存新包，或在确认可以放弃当前会话修改后向 `scene_open` 或 `scene_close` 传入 `discard: true` |
| `PKG payload exceeds 32-bit limit` 或文档过大 | 场景和项目描述各自上限 32 MiB。两种导出均要求包内条目总大小不超过 4 GiB 减 1 字节 |
