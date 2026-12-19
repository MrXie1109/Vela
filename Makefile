# Vela 解释器
#
# 为什么用 make 而不是自己写构建脚本:
#   - 依赖追踪交给编译器 (-MMD -MP), 头文件改了哪些 .o 该重编由 make 算,
#     不再靠"任意 .h 比 .o 新就全量重编"这种猜测
#   - 并发构建 (make -j) 由 make 排依赖, 不会两个进程同时写同一个 .o
#   - BUILD 可覆盖, 每个 worktree 各用各的产物目录, 互不踩踏
#
# 常用:
#   make                 构建 build/vela
#   make -j8             并行构建
#   make test            构建 + 跑 goal 验收
#   make clean           清掉产物
#   make BUILD=/tmp/b1   换一个产物目录 (多工作树共存用这个)

CXX      ?= g++
UNAME_S  ?= $(shell uname -s)

# 编译器自身的指纹, 进缓存键。
#
# 为什么要这个: 编译缓存的键原本是"源文件内容 + kCompilerVersion", 而
# kCompilerVersion 靠人记得手动 bump。踩过三次 —— 改 ForDesc 没改序列化、
# 改语法没 bump、加 checker 诊断没 bump —— 症状都一样: 新文件跑得对, 跑过的
# 文件命中缓存, 缓存里是**旧编译器的结论**, 于是"改动没生效"被伪装成"一切正常"。
#
# 现在改成让构建系统自己算: 所有 .cpp/.h 的内容哈希。改了任何源文件, 指纹就变,
# 全部缓存条目自然失效。人不用记任何东西。
ifeq ($(shell uname -s),Darwin)
  VELA_FP := $(shell cat src/*/*.cpp src/*/*.h 2>/dev/null | md5 -q | cut -c1-12)
else
  VELA_FP := $(shell cat src/*/*.cpp src/*/*.h 2>/dev/null | md5sum | cut -c1-12)
endif

CPPFLAGS += -DVELA_SOURCE_LIB='"$(CURDIR)/lib"'
CPPFLAGS += -DVELA_INCLUDE_DIR='"$(CURDIR)/include"'
CPPFLAGS += -DVELA_BUILD_FP='"$(VELA_FP)"'
CXXFLAGS ?= -std=c++17 -O2 -pthread -Wall -Wextra
CPPFLAGS += -Isrc
# libcurl 整包 vendor 在 third_party/ 下, 头文件从这里来, 静态库链进来。
CURL_DIR := third_party/curl-8.11.1
CPPFLAGS += -I$(CURL_DIR)/include -I$(CURL_DIR)/lib
# 头文件默认按 DLL 导入生成 __imp_curl_* 符号, 定义这个才走静态。
CPPFLAGS += -DCURL_STATICLIB
CPPFLAGS += -Isrc/frontend -Isrc/backend -Isrc/runtime -Isrc/infra -Isrc/tooling
LDFLAGS  += -pthread
# libcurl 静态库: 必须排在它依赖的系统库(-lws2_32 等)前面, 否则那些库
# "用完了" 才轮到 libcurl 提要求。
LDFLAGS  += $(CURL_DIR)/build/lib/libcurl.a

# Windows 上给主线程一个大栈, 深递归靠它兜底 (尾调用优化之外的情况)
# 网络走系统自带的 WinHTTP, 所以要额外链 winhttp; 别的平台没有这个库, 别加。
ifeq ($(OS),Windows_NT)
  LDFLAGS += -Wl,--stack,67108864
  LDFLAGS += -lwinhttp
  # 定时器精度: 调度器按毫秒级预算工作, Windows 默认 15.6ms 的粒度不够用
  LDFLAGS += -lwinmm
  # WaitOnAddress / WakeByAddress{One,All}: 在 api-set 里, 静态链接走这个库
  LDFLAGS += -lsynchronization
  # libcurl 的 Schannel 后端要这几个
  LDFLAGS += -lsecur32 -lcrypt32 -lws2_32 -liphlpapi -lbcrypt
else
  # 非 Windows: 网络走 dlopen 加载的 libcurl, Linux 上 dlopen 在 libdl 里。
  # macOS 上它在 libSystem 里, 加了也无害。
  LDFLAGS += -ldl
  # 这里链的是**静态** libcurl.a, 它自己的 TLS/IDN 依赖不会自动被带进来,
  # 得在它后面点名。Windows 那边 Schannel 是系统库(-- 上面已经写了),
  # 这边按 build_curl.sh 选的 OpenSSL 后端补:
  #   -lssl -lcrypto  TLS 和哈希 (curl 的 sha256 / DES / EVP 都从这里来)
  #   -lpsl           公开后缀表, 决定 cookie 域会不会被接受
  #   -lz             压缩响应
  # 缺了它们链接器只会报一堆 "undefined reference to `EVP_MD_CTX_free'",
  # 看起来像代码写错了, 其实是系统依赖没写全。
  ifeq ($(UNAME_S),Darwin)
    LDFLAGS += -framework Security -framework CoreFoundation -framework SystemConfiguration
    LDFLAGS += -lz
  else
    LDFLAGS += -lssl -lcrypto -lpsl -lz
  endif
endif


BUILD ?= build

# libcurl 静态库不存在就先编它。干净检出里没有 .a(它不进 git), 所以这一步
# 是构建的必经之路, 不是可选的准备动作。
$(CURL_DIR)/build/lib/libcurl.a:
	sh third_party/build_curl.sh

SRC := $(wildcard src/*/*.cpp)
OBJ := $(patsubst src/%.cpp,$(BUILD)/%.o,$(SRC))
DEP := $(OBJ:.o=.d)

TARGET := $(BUILD)/vela
ifeq ($(OS),Windows_NT)
  TARGET := $(BUILD)/vela.exe
endif

.PHONY: all clean test fmt

# make 默认取第一条规则当目标, 而下面有 libcurl 那条 —— 显式指定, 免得
# `make` 只编完 curl 就收工。
.DEFAULT_GOAL := all

# libvela: 标准库里那些"必须碰宿主"的部分 (math / hash / fs / io / os / time /
# random) 编成的一个动态库。Vela 侧用 `extern "vela:libvela.so"` 绑定它,
# 别的地方也能直接链它写外部函数。
#
# 它只 include include/vela.h, 不链接解释器 —— 函数表由解释器在 dlopen 之后
# 注入, 所以这个库编出来是自足的。
ifeq ($(OS),Windows_NT)
  EXT_LIB := $(BUILD)/libvela.dll
  EXT_LDFLAGS := -shared
  EXT_CFLAGS :=
else
  ifeq ($(UNAME_S),Darwin)
    EXT_LIB := $(BUILD)/libvela.dylib
    EXT_LDFLAGS := -dynamiclib
    EXT_CFLAGS := -fPIC -D_DARWIN_C_SOURCE
  else
    EXT_LIB := $(BUILD)/libvela.so
    EXT_LDFLAGS := -shared
    EXT_CFLAGS := -fPIC -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
  endif
endif
EXT_SRC := $(wildcard src/ext/*.c)

all: $(TARGET) $(EXT_LIB)

$(BUILD)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	@printf '  CXX  %s\n' $<
	@$(CXX) $(CXXFLAGS) $(CPPFLAGS) -MMD -MP -c $< -o $@

# net.c 也在这里面: 它带的 libcurl 是静态链进来的, 一个 .so 就够了 ——
# 单独再切一个只链 curl 的库, 除了多一份产物没有别的作用。
$(EXT_LIB): $(EXT_SRC) include/vela.h $(CURL_DIR)/build/lib/libcurl.a | $(BUILD)
	@printf '  CC   %s\n' $@
	@$(CC) -std=c11 -Wall -Wextra -O2 $(EXT_CFLAGS) $(EXT_LDFLAGS) -Iinclude \
		-DCURL_STATICLIB -I$(CURL_DIR)/include -o $@ $(EXT_SRC) $(LDFLAGS)

$(TARGET): $(OBJ) $(CURL_DIR)/build/lib/libcurl.a
	@printf '  LINK %s\n' $@
	@$(CXX) $(OBJ) $(LDFLAGS) -o $@
	@printf '完成: %s\n' $@

# 编译器生成的真实依赖, 不用手写
-include $(DEP)

test: all
	@VELA=$(abspath $(TARGET)) python goal/run.py

clean:
	rm -rf $(BUILD)

# 保留一个显式的全量重建, 怀疑增量的正确性时用它
rebuild:
	@$(MAKE) clean
	@$(MAKE) all

# ---------------- 文档 ----------------
#
# make doxy  -> build/doc/api/index.html
# make test  -> 跑 goal/ 下的验收用例
#
# doxygen 不在 PATH 里, 允许用 DOXYGEN 变量指定; 找不到就说清楚而不是静默不做事。
DOXYGEN ?= doxygen
doxy:
	@if command -v $(DOXYGEN) >/dev/null 2>&1; then \
		$(DOXYGEN) Doxyfile; \
	else \
		echo "找不到 doxygen。用法: make doxy DOXYGEN=/path/to/doxygen"; \
		exit 2; \
	fi
	@echo "文档: build/doc/api/index.html"
