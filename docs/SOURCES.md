# 资料与设计依据

资料核对日期：2026-11-26。只把下列资料用于相应接口或原项目事实，不把 API 存在当成组合功能已经验证成功。

## 原项目

- [Notepad4](https://github.com/zufuliu/notepad4)：官方原项目。
- [多标签需求 #165](https://github.com/zufuliu/notepad4/issues/165)：官方多标签需求与结构讨论。该项目的真正多文档改造与本项目的外部窗口管理是不同实现路线。
- [Notepad4 主程序源码](https://github.com/zufuliu/notepad4/blob/main/src/Notepad4.cpp)：主窗口、编辑器创建及消息处理。目标版本的类名和行为仍要以本地程序验证。
- [v26.10r6392 主窗口定义](https://github.com/zufuliu/notepad4/blob/v26.10r6392/src/Notepad4.h)：`WC_NOTEPAD4` 定义为 `Notepad4`。
- [v26.10r6392 的 Scintilla Win32 实现](https://github.com/zufuliu/notepad4/blob/v26.10r6392/scintilla/win32/ScintillaWin.cxx#L1802-L1837)：`WM_GETTEXT` 返回当前 UTF-16 文本。实测包含未保存内容。
- [v26.10r6392 的主题切换](https://github.com/zufuliu/notepad4/blob/v26.10r6392/src/Styles.cpp#L1165-L1181) 与 [Notepad4 的 `STYLE_DEFAULT` 定义](https://github.com/zufuliu/notepad4/blob/v26.10r6392/scintilla/include/Scintilla.h#L203-L204)：按编辑区默认样式的背景色跟随明暗。
- [v26.10r6392 的主窗口标题格式](https://github.com/zufuliu/notepad4/blob/v26.10r6392/src/Notepad4.cpp#L1560-L1639)用于解析文件名、目录和状态标记。
- [Notepad4Markdown](https://github.com/2kil/Notepad4Markdown)：参考基于编辑内容的刷新合并和过期结果丢弃。
- [md4c 0.5.3](https://github.com/mity/md4c/tree/release-0.5.3)：Markdown 解析器，MIT 许可，随项目源码固定版本。

本项目通过公开窗口接口配合原程序，不依赖 MultiPad4 或其插件，不包含原版 Notepad4 二进制。

## Windows 官方资料

| 资料 | 本设计中的用途 |
| --- | --- |
| [EnumWindows](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumwindows) | 初次及低频顶层窗口扫描 |
| [SetWinEventHook](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook) | 进程外事件通知；回调线程和重入边界 |
| [SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow) | 激活和系统前台权限限制 |
| [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos) | 定位、尺寸和 Z 顺序；不激活及异步参数 |
| [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow) | 显示状态转换的原生语义 |
| [ShowWindowAsync](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindowasync) | 排队请求恢复和最小化，无需等待编辑器处理 |
| [SendMessageTimeoutW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagetimeoutw) | 使用有超时的只读消息读取前台 Markdown 编辑控件 |
| [Rich Edit 文档流](https://learn.microsoft.com/en-us/windows/win32/controls/use-streams) | 通过 `EM_STREAMIN` 将本地生成的 RTF 交给预览窗口 |
| [Rich Edit 链接通知](https://learn.microsoft.com/en-us/windows/win32/controls/en-link) | 从通知取得鼠标消息和文字范围 |
| [DirectWrite 文字布局绘制](https://learn.microsoft.com/en-us/windows/win32/api/d2d1/nf-d2d1-id2d1rendertarget-drawtextlayout) | 在换行后的目录文字中按区间设置高亮 |
| [SHOpenFolderAndSelectItems](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shopenfolderandselectitems) | 在文件资源管理器定位本地链接目标 |
| [GetWindowPlacement](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowplacement) | 获取当前显示状态和原生还原信息 |
| [WINDOWPLACEMENT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-windowplacement) | 与屏幕定位坐标不同的放置坐标规则 |
| [IsZoomed](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-iszoomed) | 检测原生最大化，不能代替逻辑组状态 |
| [GetWindowRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowrect) | 屏幕矩形、DPI 虚拟化、不可见边框和 DWM 可见边界 |
| [DWM 窗口属性](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute) | 可见边界和隐藏在其他桌面的窗口 |
| [High DPI 开发说明](https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows) | 跨显示器缩放需要显式处理 |
| [SHAppBarMessage](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shappbarmessage) | AppBar 与系统工作区；用于说明为什么不能拿全局预留替代单组布局 |

## 设计选择与待验证项

采用 C++20/Win32、单组模式、200 DIP 侧栏、低频校准、反馈事务和 CPU/内存目标，是本项目的工程选择，不是上述资料保证的结果。

原生最大化后恢复定位的实际跳动、不同版本 Notepad4 的窗口类和标题、输入焦点、owned 弹窗、混合 DPI、最小化恢复及无响应处理，都必须用目标 Windows/Notepad4 实测。

实现者新增或更换关键 API 时，应先核对对应 Microsoft 文档并补充这里；尤其不能把进程外观察误写成可以直接修改其他进程的窗口过程。
