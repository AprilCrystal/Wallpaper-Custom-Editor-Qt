# wpe-pkg · 场景包工具

在本工具所在的文件夹打开 PowerShell，使用 `wpe-pkg.exe` 查看、提取、解包或重建 Wallpaper Engine 的 `scene.pkg`。请把 EXE 和旁边的 DLL 放在一起。运行工具无需安装 Python 或启动 Wallpaper Editor。

## 从一个包开始

将下面的示例输入换成自己的文件位置。输出父目录需要已存在，工作目录和输出文件名应当尚未使用。示例把工作副本和新包放到用户目录，与原包分开。

```powershell
$source = 'D:\samples\scene.pkg'
$work = Join-Path $HOME 'WPE-work'
$newPkg = Join-Path $HOME 'WPE-edited.pkg'
.\wpe-pkg.exe unpack $source $work
```

现在可以用文本编辑器打开 `$work\files\scene.json`，修改图层并以 UTF-8 保存。不要删除或重排每个对象的 ID。若位置或显隐属性带有绑定，编辑默认值时保留外层对象和脚本。

```powershell
.\wpe-pkg.exe pack $work $newPkg
.\wpe-pkg.exe list $newPkg
```

不修改任何文件时，上述流程可用于验证原样回包。程序只处理包内条目，外层 `project.json` 和封面均留在原处。生成的包还需要合适的外层工程才可作为完整壁纸使用。

## 命令

| 操作 | 参数与结果 |
| --- | --- |
| `list <input.pkg>` | 输出 UTF-8 JSON，含版本、数据区起点和有序条目。每个条目的偏移相对数据区起点计算 |
| `extract <input.pkg> <entry> <new-file>` | 只提取一个文件。包内路径区分大小写，使用正斜杠 |
| `unpack <input.pkg> <new-workspace>` | 把有序清单写入 `wpe-package.json`，资源位于同级 `files/` 子目录 |
| `pack <workspace> <new.pkg>` | 使用清单中的版本和路径顺序，按现有资源长度重算偏移 |
| `--help` | 显示简明参数表 |

单独提取场景描述时无需先解出所有图片和视频。

```powershell
.\wpe-pkg.exe extract $source 'scene.json' (Join-Path $HOME 'WPE-scene.json')
```

成功退出码为 0，输入或文件操作失败为 1，命令参数错误为 2。错误信息写到标准错误流。

## 清单和边界

- 工作副本的 `wpe-package.json` 包含 `format`、`version` 和有序的 `entries` 路径数组。回包不依赖原 PKG。清单外文件会被忽略，清单内文件缺失则失败。
- 资源按二进制流复制，不执行脚本，不转码音视频。程序只检验容器和文件路径，不校验用户编辑的场景语义、脚本或材质引用。
- 不覆盖已有输出。解包时使用同级临时目录，回包和单文件提取使用同级临时文件，全部写入成功后再改名。请在操作期间保持输入和目录结构稳定。
- 路径必须是有效 UTF-8 的相对路径。绝对路径、目录回退、Windows 保留名称、同名及大小写冲突均会被拒绝。工作副本和输出路径不能经过符号链接或目录联接。
- 当前接受 `PKGV` 加四位数字的连续载荷布局，不接受索引间隙、重叠或未知尾段。实测版本为 0011、0018、0019、0020、0021、0022、0023、0024。
- 限制为 100,000 个条目、16 MiB 索引、32 MiB 工作清单和至多 4,294,967,295 字节的总载荷。每个包内路径最多 4,096 个 UTF-8 字节和 64 层，每段最多 255 个 UTF-16 代码单元。系统文件名限制仍然适用。

本工具采用 MITNC-1.0，详见随附的 LICENSE。运行库各自适用其原许可，MSYS2 构建的相关许可文本位于 `licenses/`。
