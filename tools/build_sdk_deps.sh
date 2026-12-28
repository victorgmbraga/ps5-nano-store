#!/usr/bin/env bash
# Build PS5 Payload SDK static dependencies inside Docker:
#   - libmicrohttpd 1.0.1 (skipped if already installed or --tls-only is passed)
#   - mbedTLS 3.6.0
#   - libcurl 8.18.0 (with mbedTLS + Mozilla CA bundle)
set -euo pipefail

TLS_ONLY=0
if [ "${1:-}" = "--tls-only" ]; then
    TLS_ONLY=1
fi

export PATH="/opt/ps5-payload-sdk/bin:$PATH"
TARGET="/opt/ps5-payload-sdk/target"

TEMPDIR=$(mktemp -d)
trap 'rm -rf -- "$TEMPDIR"' EXIT

cd "$TEMPDIR"

export CC=prospero-clang
export CXX=prospero-clang++
export AR=prospero-ar
export NM=prospero-nm
export RANLIB=prospero-ranlib

if [ "$TLS_ONLY" -eq 0 ] && [ ! -f "$TARGET/lib/libmicrohttpd.a" ]; then
    echo "=== 1. Building libmicrohttpd 1.0.1 ==="
    wget -q -O libmicrohttpd.tar.gz https://ftp.gnu.org/gnu/libmicrohttpd/libmicrohttpd-1.0.1.tar.gz
    tar xf libmicrohttpd.tar.gz
    (
        cd libmicrohttpd-1.0.1
        ./configure --host=x86_64-pc-freebsd12 \
                    --disable-shared --enable-static \
                    --disable-curl --disable-examples \
                    --prefix="$TARGET"
        make -j"$(nproc)"
        make install
    )
fi

echo "=== 2. Building mbedTLS 3.6.0 ==="
wget -q -O mbedtls.tar.gz https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v3.6.0.tar.gz
tar xf mbedtls.tar.gz
(
    cd mbedtls-*
    make CC=prospero-clang AR=prospero-ar RANLIB=prospero-ranlib CFLAGS="-Os" lib -j"$(nproc)"
    mkdir -p "$TARGET/include" "$TARGET/lib"
    cp -r include/mbedtls include/psa "$TARGET/include/"
    cp library/libmbedtls.a library/libmbedx509.a library/libmbedcrypto.a "$TARGET/lib/"
)

echo "=== 3. Building libcurl 8.18.0 ==="
wget -q -O curl.tar.xz https://curl.haxx.se/download/curl-8.18.0.tar.xz
tar xf curl.tar.xz
(
    cd curl-8.18.0
    sed -i 's|define USE_XATTR| |g' src/tool_xattr.h
    ./configure --prefix="$TARGET" \
                --host=x86_64-pc-freebsd \
                --enable-static --disable-shared \
                --with-mbedtls="$TARGET" \
                --without-openssl \
                --without-libpsl \
                --without-zstd \
                --without-brotli \
                --without-libidn2 \
                --disable-docs \
                --disable-ftp --disable-ldap --disable-ldaps --disable-rtsp \
                --disable-proxy --disable-dict --disable-telnet --disable-tftp \
                --disable-pop3 --disable-imap --disable-smb --disable-smtp \
                --disable-gopher --disable-mqtt --disable-websockets
    make -j"$(nproc)"
    make install
)

echo "=== 4. Deploying Mozilla CA bundle ==="
mkdir -p "$TARGET/etc"
wget -q -O "$TEMPDIR/ca-bundle.crt" https://curl.se/ca/cacert.pem
if [ ! -s "$TEMPDIR/ca-bundle.crt" ] || ! grep -q "BEGIN CERTIFICATE" "$TEMPDIR/ca-bundle.crt"; then
    echo "Error: downloaded Mozilla CA bundle is empty or invalid" >&2
    exit 1
fi
chmod 0644 "$TEMPDIR/ca-bundle.crt"
mv -f "$TEMPDIR/ca-bundle.crt" "$TARGET/etc/ca-bundle.crt"

echo "PS5 SDK dependencies (libmicrohttpd, mbedTLS, libcurl, ca-bundle.crt) installed."
