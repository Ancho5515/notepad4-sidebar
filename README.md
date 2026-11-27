# Notepad4 Sidebar

Notepad4 Sidebar 是 Windows 11 x64 上的独立配套程序。它将原版 Notepad4 的主窗口对齐，在左侧显示文档标签。点击标签即可继续在原来的窗口编辑。保存、撤销和未保存提示仍由 Notepad4 处理。

## 使用

1. 运行 `Notepad4Sidebar.exe`，它会在 Windows 通知区域待命。打开 Notepad4 后，侧栏随编辑窗口显示。只有一个可识别的安装路径时会自动接管，有多个路径时可在托盘菜单中选择，也可以通过「选择 Notepad4…」指定程序。
2. 单击标签任意位置即可切换。每项先显示文件名，下一行显示所在目录，两部分随栏宽自动换行。标签间有细横线。同名但位于不同目录的文件会高亮不同的文件夹名。拖动侧栏顶部或活动编辑器的标题栏可以移动整组。侧栏宽度可在菜单中调整，范围为 140–360 DIP，默认 200 DIP。
3. 在侧栏点「最大化」进入整组最大化。Notepad4 的原生最大化也可触发该布局。用侧栏的「还原」返回普通布局。
4. 在侧栏点「最小化」可最小化整组。通过托盘「显示 / 恢复」或成员任务栏项恢复。希望每次登录后都自动待命时，在托盘菜单勾选「登录时启动」。
5. 「关闭当前标签」会请求 Notepad4 正常关闭文档。右键某个标签可解除该窗口的管理。通过托盘或侧栏菜单选择「解除管理并退出」，编辑器及其文档会保持打开。
6. 勾选侧栏顶部的「Markdown 预览」后，当前 `.md` 文档在左半区编辑，右半区显示实时预览，包括未保存的修改。取消勾选或切到其他文件类型即可恢复全宽。复选框每次启动默认关闭。侧栏与预览的背景和文字配色随当前 Notepad4 的编辑区明暗切换。
7. 在预览中左键点击目录或其他文档内链接，预览会滚到对应标题。打开网页、本地文件或目录时，按住 `Ctrl` 并点右键。网页使用 Windows 默认浏览器，本地文件在资源管理器中定位，本地目录直接打开。

默认配置保存在 `%LOCALAPPDATA%\Notepad4Sidebar\settings.ini`。`--show` 可直接显示或恢复侧栏。`--portable` 将配置保存在程序旁的 `config` 目录。`--editor "D:\Tools\Notepad4\Notepad4.exe"` 可指定编辑器路径。`--diagnostics` 在配置目录写入最多约 512 KiB 的窗口操作记录，记录不含文件标题和文档内容。

## 构建与验证

在源码目录执行以下命令。需要 Visual Studio 2022 或对应 Build Tools 的「使用 C++ 的桌面开发」、Windows SDK 和 CMake 3.25+。脚本优先使用 VS 附带的 CMake。若 Windows PowerShell 5.1 要求签名，可直接使用下文的 CMake 命令。

```powershell
pwsh -File scripts/build.ps1 -Configuration Release
pwsh -File scripts/test.ps1 -Configuration Release -Interactive
pwsh -File scripts/validate.ps1 -EditorPath 'D:\Tools\Notepad4\Notepad4.exe' -Performance -Record
```

纯逻辑测试可省略 `-Interactive`。Win32 集成和 Notepad4 验收请在交互桌面顺序运行。真实测试会驱动鼠标和键盘，请先退出已有 Sidebar，并留出本次验收所用的桌面。测试只操作 `build/validation/` 下的编辑器副本、测试文件和辅助窗口。`-Performance` 额外采样 20 个窗口空闲 60 秒的 CPU 和私有内存，`-Record` 保存最大化录屏。

单独运行 `validate.ps1 -EditorPath <原版 Notepad4.exe> -Geometry` 可验证拖动与跨屏布局，使用 `-SaveAs` 可验证另存为后的标签同步，使用 `-TabLabels` 可验证长标签换行、滚动和同名文件的目录高亮。文件名、目录和修改标记随 Notepad4 的标题更新。

使用 `validate.ps1 -EditorPath <原版 Notepad4.exe> -Markdown -Performance` 验证实时预览、未保存内容、大文档和切换性能。`-TrayThemeLinks` 验证后台待命、明暗文字对比度、链接打开和 Markdown 另存为。

不用脚本时可执行 `cmake --preset windows-x64`、`cmake --build --preset release`、`ctest --preset release`。同一配置预设也支持 `debug` 构建和测试预设。

Release EXE 位于 `build/windows-x64/Release/Notepad4Sidebar.exe`。需要 ZIP 时可运行 `pwsh -File scripts/package.ps1`，压缩包保存在 `dist/`，包含 Sidebar EXE、说明和验证报告。

## 已知限制

- 原生最大化接管后，Notepad4 的按钮仍可能显示「最大化」，过程可能短暂出现原生全宽布局。用侧栏「还原」退回普通布局。其他应用仍使用原有的 Windows 工作区。
- 首版按一个安装路径管理一个组，保留每个 Notepad4 窗口的任务栏与 Alt+Tab 项。Snap、全屏、置顶和竞争布局工具可能使窗口跳过对齐或使组暂停。可在菜单中解除管理。
- 模态对话框、无响应或权限较高的窗口可能暂时无法调整或恢复。退出时优先让文档保持可访问，后台窗口的原生最大化状态可能降级为原来普通尺寸。
- 强制结束 Sidebar 后，可通过原有任务栏项访问编辑器。原位置的恢复由正常解除管理流程完成。
- Markdown 预览要求 Notepad4 的标题显示 `.md` 扩展名，验收版本为 v26.10r6392。支持标题、强调、列表、引用、代码和表格。原始 HTML 显示为文字，图片显示替代文字。文档超过 256 KiB 或排版复杂度超过上限时会提示暂停预览。
- 标签的目录行和相对文件链接都依赖 Notepad4 标题提供的目录。标题只显示文件名时，可将 Notepad4 的标题路径格式改为「文件名优先」或「完整路径」。链接打开支持 `http`、`https` 和本地磁盘上的文件与目录。

## 文档

- [功能需求](docs/REQUIREMENTS.md)与[技术架构](docs/ARCHITECTURE.md)
- [实施计划](docs/IMPLEMENTATION_PLAN.md)、[验收计划](docs/TEST_PLAN.md)与[本地验证报告](docs/VALIDATION.md)
- [后续待办](docs/TODO.md)与[资料来源](docs/SOURCES.md)
