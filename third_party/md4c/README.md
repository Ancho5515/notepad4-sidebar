# md4c

固定到上游 [release-0.5.3](https://github.com/mity/md4c/tree/472c417005c2c71b8617de4f7b8d6b30411d78f4)，使用 [MIT 许可](LICENSE.md)。保留解析器和实体表的源码，静态编入 Sidebar。

本地补丁将 `ISANYOF_` 的强调字符表改为 `_T("*_~")`，使该常量在 `MD4C_USE_UTF16` 下与 `MD_CHAR` 同宽。
