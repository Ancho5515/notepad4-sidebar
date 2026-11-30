# Notepad4 Sidebar 本地验证

本地交付级别为**开发预览**。本报告按实际执行结果记录，Windows 宿主测试和原版 Notepad4 交互分别验收。

## 环境与命令

| 项目 | 实际环境 |
| --- | --- |
| 日期 | 2026-11-26，Asia/Shanghai |
| 系统 | Windows 11 Pro 25H2 x64，26200.9974 |
| 处理器 | AMD Ryzen 7 5800H |
| Notepad4 | 原版 `Notepad4.exe` v26.10r6392，简体中文 AVX2 x64，来自 `Downloads\Compressed\Notepad4_HD_zh-Hans_AVX2_v26.10r6392`，测试使用隔离副本 |
| 工具链 | VS 2022 17.14.36327.8，MSVC 19.44.35213，Windows SDK 10.0.26100.0，CMake 3.31.6-msvc6 |
| 目标 | `feat/window-sidebar`，VS x64，Debug 和 Release 构建，Release 静态 MSVC 运行库 |
| 主测屏 | 3840 × 2160，150%（144 DPI），底部任务栏，工作区 `[0,0,3840,2088]` |
| 副屏 | 左侧 1920 × 1080，100%（96 DPI），工作区 `[-1920,458,0,1538]` |

```powershell
pwsh -NoProfile -File scripts/build.ps1 -Configuration Release
pwsh -NoProfile -File scripts/test.ps1 -Configuration Release -Interactive
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -Performance -Record
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -Geometry
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -SaveAs
pwsh -NoProfile -File scripts/package.ps1
```

Debug 和 Release 构建成功，两个配置的 CTest 各通过 2 项。纯逻辑测试覆盖布局切分、四档 DPI、负坐标、边框换算、布局状态和过期事件。Win32 宿主测试覆盖实际定位、跨进程事件、模态、无响应隔离、快速销毁及恢复原位置。三次原版 Notepad4 验收所用的 Sidebar EXE 与打包的 Release EXE 的 SHA-256 一致。

本机 Windows PowerShell 5.1 的签名策略阻止执行 `.ps1`。构建、验收和打包脚本在 PowerShell 7 下运行，也可直接使用 CMake 和 CTest 命令。

## 场景结果

| 编号 | 结果 | 证据与范围 |
| --- | --- | --- |
| TC-01 | 受限通过 | 原版 Notepad4 从指定路径纳入，新开窗口自动加入，另一安装目录未移动。未启动 matepath。 |
| TC-02 | 受限通过 | 两个未命名窗口带独立序号，`验证😀.txt` 标题完整显示。原生另存为的同目录改名、同名换目录均同步，始终为同一标签和同一窗口。未单独验证同时打开同名异路径文件。 |
| TC-03 | 受限通过 | 100 次真实点击均确认 Scintilla 焦点及当前项。分别输入、保存及撤销成功。未单独验证滚动位置、选择和输入法候选窗。 |
| TC-04 | 受限通过 | 脏文档关闭出现原生提示，取消保留标签，不保存只关闭指定文档，未修改文档从原窗关闭后自动移除。未执行提示中的保存分支。 |
| TC-05 | 通过 | 实际拖动侧栏、拖动和缩放活动编辑器后，两编辑器重新对齐，侧栏贴合编辑区。 |
| TC-06 | 通过 | 侧栏最大化与精确还原 20 次。 |
| TC-07 | 通过 | 原生按钮真实点击 20 次，稳定耗时 P50 297 ms，P95 313 ms，最大 313 ms。 |
| TC-08 | 受限通过 | 真实标题栏双击和原生 `SC_MAXIMIZE` 通过。未执行 Win+Up 和物理系统菜单。 |
| TC-09 | 通过 | 20 次原生接管均能从侧栏还原，两个编辑器实际可见矩形回到同一区域。 |
| TC-10 | 受限通过 | 侧栏最小化收起整组，校准未恢复。成员的原生 `SC_RESTORE` 恢复整组并保留最大化。未执行任务栏点击、托盘点击或原生最小化按钮。 |
| TC-11 | 受限通过 | 另一真实 Win32 顶层窗口前台时侧栏隐藏，回到 Notepad4 后显示且可点击。未执行物理 Alt+Tab 和托盘点击。 |
| TC-12 | 受限通过 | 原生保存提示保持前台，弹窗不成为标签，正常取消与不保存。另存为对话框未新增标签，两次都保存到指定临时路径。Win32 宿主验证了禁用 owner 时拒绝移动和关闭。未执行查找或菜单动作。 |
| TC-13 | 受限通过 | 150% 和 100% 下实际对齐。125% 和 200% 只有布局逻辑测试。 |
| TC-14 | 受限通过 | 从 150% 主屏拖到左侧负坐标的 100% 副屏后，整组最大化按副屏工作区计算，误差 ≤ 2 物理像素。未切换第二种缩放组合或断开副屏。 |
| TC-15 | 受限通过 | 底部任务栏使用 `rcWork`。其他任务栏位置和自动隐藏未执行。 |
| TC-16 | 受限通过 | 真实 Sidebar 正常退出后，Notepad4 保持打开，恢复原位置且未保存的测试文本仍可保存。未执行右键解除单窗或菜单解除整组。 |
| TC-17 | 通过 | 仅强制结束本次 Sidebar 测试进程。Notepad4 窗口仍为可见的普通顶层窗口，临时文档中的未保存编辑仍可保存。 |
| TC-18 | 受限通过 | Win32 宿主阻塞消息泵 6.5 秒，另一个窗口仍可及时定位，已销毁窗口拒绝后续操作。未用真实 Notepad4 制造无响应。 |
| TC-19 | 受限通过 | 覆盖过期和回绕的时间戳、错误进程创建时间、快速窗口创建和销毁。未强制系统复用同一 HWND。 |
| TC-20 | 未执行 | 当前使用普通权限，未启动提升权限编辑器。 |
| TC-21 | 受限通过 | 便携配置重新加载，第二实例退出且原实例继续运行。未执行损坏或不可写配置、移走原程序。 |
| TC-22 | 通过 | 另一个真实 Win32 应用最大化占据完整工作区，`rcWork` 与管理前一致。 |
| TC-23 | 未执行 | 当前未运行 Snap 或第三方窗口管理器的冲突测试。 |
| TC-24 | 未执行 | 锁屏、虚拟桌面和物理显示器变更未执行。 |
| TC-25 | 受限通过 | 20 个编辑窗口空闲 60 秒，Sidebar 的 CPU、内存和真实点击 P95 均达到目标。未单独做持续标题和位置事件压力测试。 |

## 最大化测量

150% 下，默认 200 DIP 对应 300 物理像素。原生按钮接管时实测侧栏 `[0,0,300,2088]`，编辑器可见边界 `[300,0,3840,2088]`，与目标区域一致。普通布局由侧栏「还原」恢复。真实 Windows 界面检查确认原生按钮在接管后仍显示「最大化」。原生操作的计时包括由原生最大化回到右侧可见区域的过程。

本次完整记录目录为 `build/validation/20261126-151113-33328/`。`results.txt` 记录循环和实测结果，`sidebar/config/diagnostics.log` 记录窗口事务和可见边界。`maximize.avi` 记录侧栏最大化、原生按钮、双击标题栏、还原及切换到占满工作区的测试应用。

## 另存为

在原版 Notepad4 的对话框中，把 `sidebar-beta.txt` 另存为同目录的 `renamed-document.txt`，再把 `renamed-document.txt` 另存到「另存为路径」目录。两次核对了目标文件内容、原生标题、更新后的标签、标签总数和点击后的编辑区焦点。前两个文件仍可访问。记录位于 `build/validation/20261126-152106-39456/results.txt`。

确认保存到验证标签分别用时 844 ms 和 891 ms，包含原生对话框与文件写入。首次读到原生标题变化后分别在 32 ms 内和同一轮采样中确认标签更新。

这台机器的 Notepad4 原生标题包含目录，因此同名换目录也显示了新目录。侧栏的标签以原生标题为准。只显示文件名的 Notepad4 标题设置无法提供目录信息。

## 拖动、缩放与跨屏

`build/validation/20261126-152249-9964/results.txt` 记录实际鼠标拖动、原生缩放和跨屏结果。副屏最大化的侧栏为 `[-1920,458,-1720,1538]`，编辑器可见边界为 `[-1722,458,2,1540]`，偏离边界目标最多 2 物理像素，符合 3 像素验收容差。

## 性能

| 测量项 | 结果 | 目标 |
| --- | --- | --- |
| Sidebar 空闲 CPU | 单个逻辑核心的 0.182% | ≤ 0.5% |
| Sidebar 私有内存 | 4.67 MiB | ≤ 30 MiB |
| 20 个 Notepad4 进程合计 | 空闲 CPU 0.990%，私有内存 1,670.77 MiB | 单独记录 |
| 100 次点击到编辑区获得实际焦点且标签高亮 | P50 63 ms，P95 78 ms，最大 79 ms | P95 ≤ 250 ms |

空闲 CPU 按 60 秒内各进程用户态和内核态时间增量计算，并归一到一个逻辑核心。内存为窗口稳定后的进程私有提交量。录屏与空闲测量分开，短片用于观察窗口行为，稳定耗时由测试时钟记录。

## Markdown 实时预览（FR-17）

2026-11-26 在同一 Windows 11 x64 环境和原版 Notepad4 v26.10r6392 上验收，主屏为 150%。Release 的纯逻辑、Markdown 渲染和 Win32 宿主测试均通过。真实桌面使用隔离的可执行文件副本及测试文档。命令与记录如下。

```powershell
pwsh -NoProfile -File scripts/build.ps1 -Configuration Release
pwsh -NoProfile -File scripts/test.ps1 -Configuration Release -Interactive
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -Markdown -Performance
```

| 编号 | 结果 | 验收范围 |
| --- | --- | --- |
| TC-26 | 通过 | 默认未勾选。真实点击后，`.MD` 文件等宽分栏，中文标题、emoji、粗体和表格可读，焦点回到原 Scintilla 编辑区。 |
| TC-27 | 通过 | 连续 20 次未保存编辑均反映在预览控件，测试源文件保持原内容。原生查找对话框前台时隐藏预览，关闭后继续更新。 |
| TC-28 | 通过 | 切换纯文本、取消勾选或关闭最后一个 Markdown 窗口都恢复全宽。整组最大化、还原和最小化后立即恢复保留分栏行为。 |
| TC-29 | 通过 | 160 KiB 文档连续编辑、20 次快速交替切换和 320 KiB 超限提示通过。 |

| 采样 | 结果 |
| --- | --- |
| 普通 Markdown，20 次输入 | P50 203 ms，P95 218 ms，最大 219 ms |
| 160 KiB Markdown，6 次输入 | P50 313 ms，P95 359 ms，最大 359 ms |
| 160 KiB Markdown，前台空闲 20.015 秒 | Sidebar 平均占单个逻辑核心的 0.234%，进程私有内存 4.99 MiB；勾选前为 2.31 MiB |

延迟从发送桌面输入到读取到预览控件中的新文字且确认原编辑区焦点为止。记录位于 `build/validation/20261126-160524-37112/results.txt`。负坐标、分栏宽度不足及奇数像素分栏有单测覆盖。Markdown 预览跨屏和其他 Notepad4 版本尚未执行真实验收。

## 托盘、明暗跟随和链接

2026-11-27 使用 Windows 11 Pro 25H2、原版 Notepad4 v26.10r6392 x64 的项目内副本和 150% 主屏。运行前以 SHA-256 核对 Notepad4 副本，桌面验收只使用独立测试窗口、配置和文档。

```powershell
pwsh -NoProfile -File scripts/build.ps1 -Configuration Release
pwsh -NoProfile -File scripts/test.ps1 -Configuration Release -Interactive
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -TrayThemeLinks
```

| 编号 | 结果 | 证据与范围 |
| --- | --- | --- |
| TC-30 | 通过 | Windows Shell 实际注册托盘图标，无编辑器时不弹出侧栏；普通重复启动保持待命，`--show` 显示已有侧栏。随后打开 Notepad4 自动接管且保持原编辑焦点。隔离快捷方式测试覆盖创建、取消、重复操作和 `--portable` 参数。未执行实际注销登录及物理托盘菜单点击。 |
| TC-31 | 通过 | 使用原版 Notepad4 主题命令触发浅色、深色、再回浅色，预览关闭时侧栏同样跟随。读取真实界面像素检查侧栏标题、复选框、普通和选中标签，以及预览标题、正文、引用、代码与链接。最低对比度为浅色 6.94∶1、深色 8.71∶1。 |
| TC-32 | 通过 | Ctrl+右键时默认浏览器访问实际的本机测试网页，资源管理器选中含中文及空格的相对路径文件。Ctrl+左键和普通右键未发起测试网页请求。 |
| TC-33 | 通过 | Notepad4 原生另存为同时改名、换目录后，同一窗口标签同步文件名与目录，预览继续工作。原相对链接选中新目录下的文件，原生标题到标签更新为 32 ms。 |

记录和三张界面截图位于 `build/validation/20261127-085237-21676/`，对应 `results.txt`、`theme-light.bmp`、`theme-dark.bmp` 和 `theme-light-return.bmp`。

Release CTest 通过 5 项。真实纯文本另存为分别覆盖同目录改名及同文件名换目录，原生标题到标签更新分别为 31 ms 和 0 ms（同一次轮询）。记录位于 `build/validation/20261127-085325-42636/results.txt`。

| Markdown 回归 | 旧版 | 新版 |
| --- | --- | --- |
| 普通文档，20 次输入 | P50 203 ms，P95 219 ms | 复测 P50 203 ms，P95 219 ms |
| 160 KiB 文档，6 次输入 | P50 328 ms，P95 360 ms | 两次完整测试的 P50 为 328 ms，P95 为 359 ms 和 1297 ms |
| 160 KiB 文档，约 20 秒空闲 | 单核平均 0.312%，私有内存 4.63 MiB | 稳定空闲复测单核平均 0.313%，私有内存 6.49 MiB |

两次完整回归均通过最大化与还原、快速切换、未保存内容同步和超限提示。一次中止的重复测试中，复查确认原编辑器未收到完整的测试键入。记录位于 `build/validation/baseline-20261127-085525-33816/results.txt`、`build/validation/20261127-085331-12964/results.txt` 和 `build/validation/20261127-085818-42984/results.txt`。

此前的 Markdown Release 也通过了原有窗口操作和另存为回归。分别见 `build/validation/20261126-160633-15724/results.txt` 与 `build/validation/20261126-160714-33344/results.txt`。另存为改变文件名和目录时，原生标题变化到标签更新分别用时 47 ms 和 16 ms。

## 标签换行与同名目录高亮

2026-11-27 在 Windows 11 x64、144 DPI 主屏上使用原版 Notepad4 v26.10r6392 的隔离副本。两个同名测试文件分属 `North_甲方_workspace` 和 `South_乙方_workspace` 目录。Release 构建成功，CTest 通过 6 项。

```powershell
pwsh -NoProfile -File scripts/build.ps1 -Configuration Release
pwsh -NoProfile -File scripts/test.ps1 -Configuration Release -Interactive
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -TabLabels
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -SaveAs
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -TrayThemeLinks
pwsh -NoProfile -File scripts/validate.ps1 -EditorPath '<原版 Notepad4.exe>' -Markdown
```

| 编号 | 结果 | 真机验证 |
| --- | --- | --- |
| TC-34 | 通过 | 栏宽从 200 DIP 调到 140 DIP 后两段文字完整换行。两个测试文件分别高亮自己的差异目录，共同路径保持普通字色。实测一像素分隔和深浅色文字，选中行的目录高亮对比度超过 4.5∶1。 |
| TC-35 | 通过 | 标签高于视口时，逐步滚到完整目录末尾。点击末尾激活对应原版窗口，右键打开标签菜单。关闭一个同名窗口后，剩余标签去掉差异高亮。 |
| TC-02/12 | 通过 | 原生另存为的同目录改名和保留文件名换目录均更新原标签，标签数保持不变。可从新标签进入原编辑窗口。 |
| TC-30 至 TC-33 | 通过 | 托盘、明暗切换、打开链接以及 Markdown 另存为后使用新目录的回归通过。 |
| TC-26 至 TC-29 | 复测通过 | 小文档刷新 P95 为 219 ms，160 KiB 文档 P95 为 375 ms。首次回归有一次原生正文已更新、预览在 1300 ms 内未刷新。 |

目录高亮、完整标签和滚动到末尾的截图见 `build/validation/20261127-093052-26764/` 下的 `tab-labels-light.bmp`、`tab-labels-dark.bmp` 和 `tab-labels-scroll-tail.bmp`。另存为和预览回归记录见 `build/validation/20261127-093103-29492/`、`build/validation/20261127-093132-38776/`、`build/validation/20261127-093143-40736/` 和 `build/validation/20261127-093307-29292/` 的 `results.txt`。其他 DPI 下的新标签绘制未进行本次真实验收。

## Markdown 文档内跳转

2026-11-27 在 Windows 11 Pro 25H2 x64（26200.9974）、144 DPI、原版 Notepad4 v26.10r6392 上验证。Release 构建成功，CTest 通过 6 项。真机使用独立的 Notepad4 实例和新版预览组件，现有侧栏继续运行。

```powershell
cmake --preset windows-x64 -B build/anchors-x64
cmake --build build/anchors-x64 --config Release -- /m:1 /nodeReuse:false
ctest --test-dir build/anchors-x64 -C Release --output-on-failure
.\build\anchors-x64\Release\notepad_tests.exe --markdown-anchors '<原版 Notepad4.exe>' '.\build\validation\anchors-fixture'
```

| 编号 | 结果 | 真机验证 |
| --- | --- | --- |
| TC-36 | 通过 | 实际左键滚到编号中文标题、百分号编码的第二个同名标题和文档顶部，编辑焦点留在 Notepad4。缺失锚点发出提示并保留滚动位置。点击空白、左键点击相对文件链接、拖选文字均不跳转。切换预览为深色后，实测标题文字及背景像素，视口仍在目标章节。 |
| TC-36 文档副本 | 通过 | 在指定接口文档副本中左键点击目录的「概述」和「设置亮度」，画面分别滚到「1. 概述」和「8.1 设置亮度」。原文 SHA-256 前后一致。 |

指定文档的 111 处文档内链接中，102 处能匹配解析出的标题，9 处涉及 6 个缺失锚点，例如 `#6-修缝功能`，正文编号为 16。

记录见 `build/validation/anchors-release-20261127-102456-7408/results.txt`，跳转前后的测试截图见同目录 `fixtures/anchors-before.bmp` 和 `fixtures/anchors-after.bmp`。本轮未执行完整程序的托盘与外部链接交互回归，现有侧栏在同一桌面占用单实例入口。

## 应用图标

2026-11-27 在 Windows 11 Pro 25H2 x64（26200.9974）上验证 TC-37。Release 构建成功，CTest 通过 6 项。

- Windows Shell 在 Release EXE 中识别出一组 32 位透明图标，含 16、20、24、32、40、48、64、128 和 256 像素资源。逐帧和源 ICO 对比一致。
- 在浅色与深色背景上查看 16、24 和 32 像素资源，左侧青绿色标签和右侧文档均可辨认。预览见 `build/icon-design/tray-sizes.png`。
- 独立测试进程使用同一份侧栏代码和图标资源。在 150% 缩放的实际 Windows 通知区域中注册并绘出了图标，托盘截图见 `build/icon-design/tray-icon.bmp`。100% 与 200% 的托盘未在真实桌面重测。

## 关闭最后一个文档后退回托盘

2026-11-27 在 Windows 11 Pro 25H2 x64（26200.9974）、144 DPI 主屏和原版 Notepad4 v26.10r6392 上验证。Release 构建位于 `build/standby-x64`，CTest 通过 6 项。

| 编号 | 结果 | 真机验证 |
| --- | --- | --- |
| TC-30 | 通过 | 侧栏处于前台时关闭最后一个测试文档，标签清空，侧栏自动隐藏且托盘图标仍在。空组执行 `--show` 保持隐藏和当前焦点。重新打开文档后侧栏自动显示。有文档时可恢复最小化的组，关闭最后一个已最小化的窗口后也可重新打开文档。 |
| TC-31 至 TC-33 | 通过 | 深浅主题文字可读，`Ctrl+右键` 正常打开测试网页及定位本地文件。Markdown 另存为改名换目录后，侧栏和相对链接同步。 |
| TC-02/12 | 通过 | 原生另存为分别验证同目录改名和同名换目录。标签数量保持一致，原标签同步后仍可切回编辑窗口。 |

使用 Release 目录的 `notepad_tests.exe` 运行 `--tray-theme-links` 和 `--save-as`。记录分别见 `build/validation/empty-sidebar-20261127-110409-21552/tray-results.txt` 和 `build/validation/empty-sidebar-20261127-110409-21552/save-as-results.txt`。

## Mermaid 流程图预览

2026-11-30 在 Windows 11 Pro 25H2 x64（26200.9974）、144 DPI 和原版 Notepad4 v26.10r6392 上验证。使用 VS 2022 17.14.36327.8、MSVC 19.44.35213、Windows SDK 10.0.26100.0 和 CMake 3.31.6-msvc6 构建 Release。CTest 通过 6 项，包括 Mermaid 图形生成、源码回退、回边标签避让和 Win32 宿主测试。

```powershell
cmake --preset windows-x64 -B build/mermaid-x64
cmake --build build/mermaid-x64 --config Release -- /m:1 /nodeReuse:false
ctest --test-dir build/mermaid-x64 -C Release --output-on-failure
.\build\mermaid-x64\Release\notepad_tests.exe --markdown-mermaid '<原版 Notepad4.exe>' '.\build\validation\mermaid-fixture'
```

| 编号 | 结果 | 真机验证 |
| --- | --- | --- |
| TC-38 图形、主题与错误回退 | 通过 | 原文档副本的 4 张图在明暗模式下均嵌入 Rich Edit。逐像素检查子图颜色并查看首张图的中文节点、虚线、双向箭头及后续表格。专用测试文档中的错误图仍显示源码。原文 SHA-256 前后一致。 |
| TC-38 未保存编辑与撤销 | 未通过 | 隔离脚本发出修复按键后，4 秒内未检测到第二张图。撤销步骤未执行。 |
| TC-36 标题锚点 | 通过 | 实际左键跳转到编号和重复的中文标题并返回顶部。缺失锚点保留当前位置，编辑焦点留在 Notepad4。 |

图形与主题验收记录及截图位于 `build/validation/mermaid-sample-final-20261130-164204/`，实时编辑记录位于 `build/validation/mermaid-live-20261130-164158/results.txt`，锚点记录位于 `build/validation/mermaid-anchors-20261130-164209/results.txt`。界面验收使用实际 Notepad4 与新版预览组件。完整应用的托盘流程和其他 DPI 未在本次重测。

## 一键构建与登录启动

2026-11-30 使用 Windows PowerShell 5.1 运行根目录 `build.cmd`。当前用户的 Windows 登录启动快捷方式已迁移到 `build/windows-x64/Release/Notepad4Sidebar.exe`，由该快捷方式启动新版后，运行中的重复构建仍能成功替换该路径的 EXE。旧 `standby-x64`、Debug、开发测试程序和编译中间文件已清除。隔离验证确认编译失败时可继续使用上一个 Release，并且重复并发运行会在清理前退出。

## Markdown 表格边框

2026-11-30 使用原版 Notepad4 v26.10r6392 和实际 Rich Edit 预览验证 TC-31。`notepad_tests.exe --markdown-table '<原版 Notepad4.exe>' '<验收目录>'` 在明暗两种主题下检测到表格上下外框和三条内部横线均为当前主题色。截图和日志位于 `build/validation/table-table-20261130-174139/`。CTest 6 项通过，TC-36 的标题锚点交互回归通过。
