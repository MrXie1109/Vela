# 跨平台

> English master: [portability.md](portability.md)

Windows 是主要开发平台，Linux / macOS 应该能编译，但**没有在那边验证过**。

## 各部分的平台依赖

| 部分 | Windows | Linux | macOS |
|---|---|---|---|
| 文件系统 | `std::filesystem` | 同 | 同 |
| 线程 | `std::thread` | 同 | 同 |
| 终端（原始模式、窗口大小） | `SetConsoleMode` | `termios` + `ioctl` | `termios` + `ioctl` |
| 路径分隔符 | 分支处理 | 同 | 同 |
| 彩色输出 | 分支处理 | 同 | 同 |
| 缓存的文件时间 | `_stat64` | `stat` | `stat` |
| **网络** | libcurl（Schannel） | libcurl（OpenSSL） | libcurl（SecureTransport） |
| **调度器的阻塞唤醒** | `WaitOnAddress` | `futex` | `__ulock_wait` |
| 定时器精度 | `timeBeginPeriod(1)` | 默认够 | 默认够 |
| 主线程栈 | `-Wl,--stack,67108864` | 默认够 | 默认够 |

Windows 上的窗口大小来自 `GetConsoleScreenBufferInfo`，原始模式来自
`SetConsoleMode`；另外两个平台上 `termios` 加 `ioctl` 两件事都管。网络那一行三个
平台都是同一份静态链进来的 libcurl（见下一节），区别只在 TLS 后端。

## 两处需要额外说明

### 网络：一份 vendor 的 libcurl，三套 TLS 后端

三个平台走同一份 libcurl，整包 vendor 在 `third_party/curl-8.11.1`，静态链接。
运行时不找系统里的 libcurl。

- `sh third_party/build_curl.sh` 产出
  `third_party/curl-8.11.1/build/lib/libcurl.a`。干净检出里没有这个文件，所以
  Makefile 会先编它，再把它排在系统库前面链进来。
- TLS 后端是编 curl 时选的：Windows 用 Schannel（不用装东西），Linux 用
  OpenSSL（要 `libssl-dev`），macOS 用 SecureTransport（系统自带）。
- `src/runtime/net_curl.cpp` 是唯一 include curl 头的地方。
  `src/runtime/net.cpp` 把五个入口（`get` `post` `head` `request` `download`）
  映到同一次 exchange 上，响应处理只写一遍。
- 失败是一个值，不是崩溃：`net.*` 返回 `Ok(...) | Err(Str)`，连不上或者 TLS
  出错都以 `Err` 带 libcurl 的消息回来。

为什么不自己写 socket：HTTPS 要 TLS，自己写 TLS 是另一个项目的体量；只做
`http://` 的话 `net.get("https://...")` 就没法用，那等于没做。

为什么 vendor 而不是运行时加载系统库：三个平台的 soname、头文件位置、TLS 后端
都不一样，`pkg-config` 或 `dlopen` 猜一遍比直接编一份已知的确定得多。代价是仓库
大 30MB。

libcurl 的许可是 [MIT/X derivative](https://curl.se/docs/copyright.html)，
官方明确允许商用、修改、闭源，条件只是保留版权声明。这里没有改它一行代码，
只是静态链进来。

### 调度器：三个平台三套阻塞原语

`navis_wait` / `nauta_main_loop` 要"睡到有活为止"。三个平台各有一套：

| 平台 | 原语 | 能等多大的字 |
|---|---|---|
| Windows | `WaitOnAddress` / `WakeByAddressSingle` | 任意大小的原子变量 |
| Linux | `SYS_futex` + `FUTEX_WAIT_PRIVATE` | **只能 32 位** |
| macOS | `__ulock_wait` / `__ulock_wake` | **只能 32 位** |

因为后两者只能等 32 位，而队列头是 64 位指针，所以有一个配套的
`g_q_epoch`（`unsigned`，每次 push +1）。Windows 上等 `g_q_head` 也行，
但为了三边逻辑一致，统一等 epoch。

**如果哪天加了第四个平台**：在 `src/backend/bc_vm.cpp` 的 `wait_on` 里加一条
`#elif`，或者退回最后的 `#else`（有界睡眠，能跑但并行性能明显下降）。

## 没验证的部分

**这个仓库只在 Windows 上构建和测试过。** 上面那张表是按代码里的 `#ifdef`
分支读出来的，不是构建验证出来的。

要做真跨平台，缺三件：

1. **一次 Linux 构建** —— `make -j8` 应该能过，所有平台相关的都有分支
2. **一次 macOS 构建** —— 同上
3. **各跑一次 `tools/verify_clean.sh`** —— 特别是并行用例。
   `goal/groups/parallel.vela` 里有按墙钟卡时间的断言（比如「`64 x 50ms`
   必须重叠、1600ms 内跑完」），那些阈值是按 Windows 的量级定的

第 3 条最可能出问题：换一套阻塞原语就足以让这些阈值偏移，哪怕代码一点没错。

## 已知会退化的地方

如果某个平台没有对应的阻塞原语（走到 `#else` 那条分支），`wait_on` 会退化成
`sleep_for`：能跑，但每个切片都在睡，并行性能会明显掉。这不是正确性问题，
是性能问题。
