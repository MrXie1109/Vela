# 2 规范性引用

下列文档中的条款通过本规范的引用而成为本规范的条款。凡是注日期的引用，
只有该版本适用；凡是不注日期的，其最新版本适用。

2.1 **The Unicode Consortium. The Unicode Standard.**
用于第 5.2 节的标识符规范化，以及第 5.8 节的全角字符识别。

2.2 **RFC 3629. UTF-8, a transformation format of ISO 10646.**
用于第 5.1 节的源文件编码。

2.3 **IEEE 754-2019. Standard for Floating-Point Arithmetic.**
用于第 7.3 节 `Float` 的语义。Vela 的 `Float` 对应 IEEE 754 的
binary64（双精度）。

2.4 **ISO/IEC 9899（C 语言标准）第 7.20 节。**
用于第 16.5 节 `time` 模块的时钟语义——宿主时钟由实现决定，本规范只要求
单调不减（见 16.5.1）。
