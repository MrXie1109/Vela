#!/bin/sh
# 构建 vendor 进来的 libcurl 静态库。三个平台同一套，靠 cmake 自己选 TLS 后端。
#
#   Windows  Schannel（系统自带，不用装任何东西）
#   Linux    OpenSSL（要装 libssl-dev）
#   macOS    SecureTransport（系统自带）
#
# 产物: third_party/curl-8.11.1/build/lib/libcurl.a
# 顶层 Makefile 直接链它，所以编完 curl 才能编 vela。

set -e

# cmake 未必在 PATH 里(便携版通常放在 ~/bin)。找一个能用的。
CMAKE=""
for c in cmake "$HOME/bin/cmake.bat" "$HOME/bin/cmake"; do
  if command -v "$c" >/dev/null 2>&1 || [ -x "$c" ]; then CMAKE="$c"; break; fi
done
if [ -z "$CMAKE" ]; then
  echo "找不到 cmake。装一个, 或者把便携版放到 ~/bin。" >&2
  echo "  https://cmake.org/download/" >&2
  exit 1
fi

CURL_SRC="$(cd "$(dirname "$0")/curl-8.11.1" && pwd)"
BUILD="$CURL_SRC/build"

if [ -f "$BUILD/lib/libcurl.a" ]; then
  echo "libcurl.a 已存在，跳过。要重建就先 rm -rf $BUILD"
  exit 0
fi

# TLS 后端
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) TLS="-DCURL_USE_SCHANNEL=ON" ;;
  Darwin)               TLS="-DCURL_USE_SECTRANSP=ON" ;;
  *)                    TLS="-DCURL_USE_OPENSSL=ON" ;;
esac

mkdir -p "$BUILD"
cd "$BUILD"

# 只要 HTTP(S)：砍掉其它所有协议和后端，静态库才小。
"$CMAKE" -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DBUILD_SHARED_LIBS=OFF \
  -DBUILD_CURL_EXE=OFF \
  -DBUILD_TESTING=OFF \
  $TLS \
  -DCURL_ZLIB=OFF \
  -DCURL_BROTLI=OFF \
  -DCURL_ZSTD=OFF \
  -DUSE_LIBIDN2=OFF \
  -DCURL_DISABLE_LDAP=ON \
  -DCURL_DISABLE_LDAPS=ON \
  -DCURL_DISABLE_RTSP=ON \
  -DCURL_DISABLE_DICT=ON \
  -DCURL_DISABLE_TELNET=ON \
  -DCURL_DISABLE_TFTP=ON \
  -DCURL_DISABLE_POP3=ON \
  -DCURL_DISABLE_IMAP=ON \
  -DCURL_DISABLE_SMB=ON \
  -DCURL_DISABLE_SMTP=ON \
  -DCURL_DISABLE_GOPHER=ON \
  -DCURL_DISABLE_MQTT=ON \
  -DCURL_DISABLE_FTP=ON \
  -DCURL_DISABLE_FILE=ON \
  -DCURL_DISABLE_PROXY=OFF \
  -DUSE_NGHTTP2=OFF \
  -DCURL_USE_LIBSSH2=OFF \
  -DCURL_USE_LIBPSL=OFF \
  -DHTTP_ONLY=ON \
  -DBUILD_LIBCURL_DOCS=OFF \
  -DBUILD_MISC_DOCS=OFF \
  -DENABLE_CURL_MANUAL=OFF \
  "$CURL_SRC"

make -j"$(nproc 2>/dev/null || echo 4)"

echo
echo "搞定: $BUILD/lib/libcurl.a"
