# Notepad4 内嵌侧栏

这是原版 Notepad4 的 Windhawk Mod。它把同一份 `Notepad4.exe` 打开的多个文档集中在左侧标签栏。每份文档仍由原版 Notepad4 管理，切换标签时只显示当前文档的窗口。

## 功能

- 点击左侧标签切换文档。鼠标悬浮时，点击标签右侧的「×」关闭对应文件。
- 关闭当前文档后，剩余窗口沿用当前窗口的位置、大小和最大化状态，直到最后一份文件关闭。未保存修改由 Notepad4 提示处理。
- 左侧栏可拖动调整宽度、折叠和展开，也可以切换完整路径显示。
- 打开 `.md` 文件后，点击菜单栏右侧的「Markdown 预览」显示右侧预览。支持表格、代码块和 Mermaid 流程图，预览会随未保存的正文修改更新。

## 在 Windhawk 中安装

1. 在 Windhawk 选择「新建 Mod」，或打开已有的「Notepad4 内嵌侧栏」编辑器。将 [单文件源码](notepad4-embedded-sidebar.wh.cpp) 全文粘贴到编辑器。
2. 核对文件顶部的 `@include`。默认匹配 `%USERPROFILE%\Downloads\Compressed\Notepad4_HD_zh-Hans_AVX2_v26.10r6392\Notepad4.exe`。如果 Notepad4 装在其他位置，将该值改为实际的 `Notepad4.exe` 完整路径。
3. 点击「编译 Mod」并启用。若 Windhawk 的全局进程排除列表为 `*`，请在「设置 → 更多高级设置 → 包含的进程列表」追加同一个 EXE 路径并应用。
4. 在 Notepad4 中用「新建窗口」打开更多文件，或以 `Notepad4.exe /n "文档完整路径"` 打开。同一个 EXE 路径的窗口会进入同一标签组。

在 Windhawk 停用 Mod 后，编辑区恢复原版布局，侧栏隐藏的文档窗口会重新显示。

## 兼容性

v0.3.4 已在 Windows 11 x64、Notepad4 26.10.6392 x64 和 Windhawk 1.7.3 上验证。Markdown 预览适用于 256 KiB 以内的文档，窗口过窄时会暂时收起。
