# Notepad4 Sidebar

Notepad4 Sidebar 是 Windows 11 x64 上的独立配套程序。它将原版 Notepad4 的窗口对齐，在左侧显示可切换的文档标签，并为 Markdown 提供实时预览。保存、撤销和关闭提示由 Notepad4 处理。

## 安装与启动

准备原版 Notepad4，已在 v26.10r6392 x64 上验证。已有 Release EXE 时可直接运行。若从源码构建，请安装 Visual Studio 2022 或 Build Tools 的「使用 C++ 的桌面开发」、Windows SDK 和 CMake 3.25+，然后双击仓库根目录的 `build.cmd`。

脚本将新版发布到固定路径 `build/windows-x64/Release/Notepad4Sidebar.exe`，同步本项目已有的「登录时启动」快捷方式，并清理闲置的编译目录、调试版、测试程序和编译中间文件。验收记录、测试输入和便携配置可以继续使用。

需要编译测试程序时，在仓库根目录运行开发构建命令。

```powershell
pwsh -File scripts/build.ps1 -Configuration Release
```

构建后运行 `build/windows-x64/Release/Notepad4Sidebar.exe`。也可以依次执行 `cmake --preset windows-x64` 和 `cmake --build --preset release` 生成同一个 EXE。更新版本时，先在托盘选择「解除管理并退出」，再运行新版。

## 使用

1. Sidebar 启动后在 Windows 通知区域待命。打开 Notepad4 文档时侧栏自动显示，关闭最后一个标签后自动退到托盘。发现多个安装路径时，从托盘菜单选择要管理的 Notepad4。勾选「登录时启动」可在每次登录时启动 Sidebar。
2. 单击标签任意位置即可切换文档。文件名与目录分开显示，各自自动换行，标签之间用细横线分隔。同名文件会突出显示不同的目录部分。另存为后，原标签同步文件名和目录。
3. 拖动侧栏顶部或活动编辑器标题栏可移动整组。使用侧栏按钮最大化、还原或最小化整组。也可以从托盘「显示 / 恢复」找回窗口。右键标签可解除对应窗口的管理，「关闭当前标签」交由 Notepad4 处理保存提示。
4. 勾选「Markdown 预览」后，当前 `.md` 文档在左侧编辑，右侧实时显示正文和未保存修改。侧栏与预览的背景和文字配色随 Notepad4 的明暗主题切换。
5. 在预览中左键点击目录链接可跳到正文标题，`#` 可回到文档顶部。锚点找不到标题时会给出提示。打开网页或本地路径时用 `Ctrl+右键`，网页交给默认浏览器，文件和目录交给资源管理器。

标签目录和相对文件链接需要 Notepad4 的窗口标题显示路径，可选择「文件名优先」或「完整路径」。Markdown 预览需要标题显示 `.md` 扩展名，超过 256 KiB 或排版复杂度上限时会暂停。图片显示替代文字，原始 HTML 显示为文字。

标记为 `mermaid` 的围栏代码块会在正文中显示 `flowchart` 和 `graph` 流程图。中文标签、子图、连线与样式在本机渲染，默认配色随预览主题切换。其他 Mermaid 图型、语法错误和超出渲染上限的图会显示源码。

配置默认保存在 `%LOCALAPPDATA%\Notepad4Sidebar\settings.ini`。`--portable` 将配置保存在程序旁的 `config` 目录，`--show` 可恢复仍有文档的整组，`--editor "D:\Tools\Notepad4\Notepad4.exe"` 可指定编辑器。

构建后的测试命令、桌面验证结果和窗口行为限制见 [本地验证报告](docs/VALIDATION.md)。
