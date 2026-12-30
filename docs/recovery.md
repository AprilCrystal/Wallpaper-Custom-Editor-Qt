# 阶段 18 · 工程恢复与最近项目

## 参考与选择

| 代码或规范 | 许可 | 采用的做法 |
| --- | --- | --- |
| [Krita v5.2.6 · KisDocument.cpp](https://github.com/KDE/krita/blob/v5.2.6/libs/ui/KisDocument.cpp#L1425-L1466) | LGPL-2.0-or-later | 只在文档变脏并且上次备份后再次编辑时触发。将一致的只读状态交给后台写盘，失败保留重试机会。 |
| [Kdenlive v24.12.0 · projectmanager.cpp](https://github.com/KDE/kdenlive/blob/v24.12.0/src/project/projectmanager.cpp#L728-L756) | GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL | 用锁区分遗留数据和仍在运行的会话。原工程已更新时允许比较和恢复副本，不按时间戳自动覆盖原工程。 |
| [Qt Creator v15.0.0 · editormanager.cpp](https://github.com/qt-creator/qt-creator/blob/v15.0.0/src/plugins/coreplugin/editormanager/editormanager.cpp#L2372-L2406) 和 [documentmanager.cpp](https://github.com/qt-creator/qt-creator/blob/v15.0.0/src/plugins/coreplugin/documentmanager.cpp#L1326-L1340) | LicenseRef-Qt-Commercial OR GPL-3.0-only WITH Qt-GPL-exception-1.0 | 自动保存与常规保存分开。最近项目成功打开后移到顶部，按路径去重并限制条数。 |
| [QSaveFile](https://doc.qt.io/qt-6/qsavefile.html)、[QLockFile](https://doc.qt.io/qt-6/qlockfile.html)、[QStorageInfo](https://doc.qt.io/qt-6/qstorageinfo.html)、[QStandardPaths](https://doc.qt.io/qt-6/qstandardpaths.html) | 项目现有 Qt 6 Core 依赖 | 使用应用私有目录、原子提交、独占写入和可用空间检查。长会话禁用仅因经过一段时间就认定锁失效的行为。 |

以上引用用于比较源码设计。实现沿用 WPE 的 Windows x64 依赖和 MIT-NoClaude 许可。没有复制引用项目的代码、界面文件或资产。

## 设计边界

- 把带未导出图片、视频、脚本、遮罩和网格的工程恢复为独立的脏文档。快照应保存当前场景原始字节、工程字段和属性基线。正常导出仍按原有规则去掉工坊发布身份。恢复数据只在用户本地存放。
- 新场景、单个包、含描述文件的工程和已展开工作区都应可恢复。资源版本未变时复用同一会话中已提交的资源，避免每次移动一个图层都再次写入整个视频。编辑时按快照中的独立索引、内存文件和只读流写盘，不能从后台改变文档的文件位置、撤销栈或原生播放状态。
- 先提交完整资源，再发布恢复点。损坏、中断或空间不足时保留上一份可用记录。恢复前验证长度、内容摘要、工程结构和资源索引，原件已更改或丢失时仍可恢复。相同机器上的活跃会话不能相互清理。清理仅限于当前选定并确认归属的文件。
- 桌面界面提供自动保存、手动创建、列表、恢复、检查和移除。最近项目与恢复点分开。所有路径须按当前权限重新检查，读取记录不授予访问记录内路径的权限。CLI 和 MCP 仅在会话明确配置后写入指定工作目录。恢复不触发脚本或启动播放器。
- 核对原始场景、控制项、脚本、未知字段及全部未编辑资源，另测损坏、链接、锁冲突、进程提前退出、只读与无剩余空间。恢复后的新操作可撤销，恢复点记录已应用的编辑结果，不序列化旧进程的撤销命令或尚未确认的对话框输入。

上面列出设计与验证目标，实际完成记录另列。
