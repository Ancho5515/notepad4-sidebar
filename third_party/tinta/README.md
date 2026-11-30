# Tinta Mermaid 流程图模块

`mermaid.cpp` 和 `mermaid.h` 来自 [Tinta 的 d6dfc7b1 提交](https://github.com/oipoistar/tinta/tree/d6dfc7b1f6b216c50d25bf8f792f028687a338fb)，以 MIT 许可使用。

本仓库适配了双向箭头、子图样式和未闭合子图的源码回退，并在流程图模块内保留了 YAML 前置块的跳过逻辑。外侧连线为标签预留空间，避免遮挡中间节点。流程图布局由该模块计算，图形由 Sidebar 通过 Windows GDI+ 绘制。
