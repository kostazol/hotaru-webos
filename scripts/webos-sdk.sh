#!/usr/bin/env bash
# scripts/webos-sdk.sh - install what ./build.sh needs into ~/webos-sdk (macOS arm64/x86_64 or
# Linux aarch64): webosbrew's native toolchain (cross gcc, sysroot with SDL2 and NDL DirectMedia)
# and ares-cli-rs (ares-package makes the .ipk). Skips what is already there. CI runs it too.
#
#   scripts/webos-sdk.sh
#
# Env: WEBOS_SDK (default ~/webos-sdk).
set -euo pipefail

TOOLCHAIN_TAG="webos-d7ed7ee.6"
ARES_TAG="v0.7.0"
SDK="${WEBOS_SDK:-$HOME/webos-sdk}"

case "$(uname -s)-$(uname -m)" in
    Darwin-arm64)
        TOOLCHAIN_ASSET="arm-webos-linux-gnueabi_sdk-buildroot_darwin-arm64.tar.bz2"
        ARES_NAME="ares-cli-rs-$ARES_TAG-macos-aarch64"
        ;;
    Darwin-x86_64)
        TOOLCHAIN_ASSET="arm-webos-linux-gnueabi_sdk-buildroot_darwin-x86_64.tar.bz2"
        ARES_NAME="ares-cli-rs-$ARES_TAG-macos-x86_64"
        ;;
    Linux-aarch64)
        TOOLCHAIN_ASSET="arm-webos-linux-gnueabi_sdk-buildroot_linux-aarch64.tar.bz2"
        ARES_NAME="ares-cli-rs-$ARES_TAG-linux-aarch64"
        ;;
    *)
        echo "error: no webOS toolchain build for $(uname -s)-$(uname -m)" >&2
        exit 1
        ;;
esac
mkdir -p "$SDK/bin"

if [ ! -f "$SDK/arm-webos-linux-gnueabi_sdk-buildroot/environment-setup" ]; then
    echo "== toolchain $TOOLCHAIN_TAG"
    curl -fL --retry 3 "https://github.com/webosbrew/native-toolchain/releases/download/$TOOLCHAIN_TAG/$TOOLCHAIN_ASSET" |
        tar xj -C "$SDK"
    (cd "$SDK/arm-webos-linux-gnueabi_sdk-buildroot" && ./relocate-sdk.sh)
fi

if [ ! -x "$SDK/bin/$ARES_NAME/ares-package" ]; then
    echo "== ares-cli-rs $ARES_TAG"
    curl -fL --retry 3 "https://github.com/webosbrew/ares-cli-rs/releases/download/$ARES_TAG/$ARES_NAME.tar.gz" |
        tar xz -C "$SDK/bin"
fi

echo "webOS SDK ready in $SDK"
