#!/bin/sh
# Builds a minimal static libcurl (+ static OpenSSL if needed) into vendor/.
# Idempotent: re-running is a no-op once vendor/done exists.
set -e
cd "$(dirname "$0")"
[ -f vendor/done ] && exit 0
mkdir -p vendor

CURL_VER=8.14.1
HERE=$(pwd)

# ---- 1. static OpenSSL (prefer system-wide, fall back to distro deb) ----
SSL_PREFIX=/usr
if [ ! -f /usr/lib/x86_64-linux-gnu/libssl.a ]; then
  echo "hch-vendor: no system libssl.a, fetching libssl-dev package..."
  cd vendor
  apt-get download libssl-dev >/dev/null 2>&1 || {
    echo "hch-vendor: apt download failed — install libssl-dev (dev headers) and retry"; exit 1; }
  dpkg -x libssl-dev_*.deb ssl
  rm -f libssl-dev_*.deb
  cd "$HERE"
  SSL_PREFIX=$HERE/vendor/ssl/usr
fi
SSL_LIBDIR=$SSL_PREFIX/lib/x86_64-linux-gnu
[ -f "$SSL_LIBDIR/libssl.a" ] || { echo "hch-vendor: libssl.a not found under $SSL_PREFIX"; exit 1; }
echo "hch-vendor: openssl: $SSL_LIBDIR"

# ---- 2. curl source ----
cd vendor
if [ ! -d curl-$CURL_VER ]; then
  echo "hch-vendor: downloading curl $CURL_VER..."
  curl -fsSLo curl.tar.xz https://curl.se/download/curl-$CURL_VER.tar.xz
  tar xf curl.tar.xz && rm curl.tar.xz
fi
cd curl-$CURL_VER

# ---- 3. build minimal static libcurl (HTTP/HTTPS only) ----
if [ ! -f lib/.libs/libcurl.a ]; then
  echo "hch-vendor: configuring curl (minimal)..."
  CPPFLAGS="-I$SSL_PREFIX/include -I$SSL_PREFIX/include/x86_64-linux-gnu" \
  LDFLAGS="-L$SSL_LIBDIR" \
  ./configure --quiet \
    --disable-shared --enable-static --with-openssl \
    --without-zlib --without-brotli --without-zstd --without-libpsl \
    --without-libidn2 --without-nghttp2 --without-nghttp3 \
    --without-libssh --without-libssh2 --without-gssapi --without-librtmp \
    --disable-ftp --disable-file --disable-ldap --disable-ldaps --disable-rtsp \
    --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap \
    --disable-smb --disable-smtp --disable-gopher --disable-mqtt --disable-ws --disable-ipfs \
    --disable-manual --disable-libcurl-option --disable-cookies --disable-alt-svc \
    --disable-hsts --disable-netrc --disable-dnsshuffle --disable-ntlm \
    --with-ca-bundle=/etc/ssl/certs/ca-certificates.crt --with-ca-path=/etc/ssl/certs \
    --prefix="$HERE/vendor/curl-install" >/dev/null
  echo "hch-vendor: compiling curl..."
  make -C lib -j"$(nproc)" >/dev/null 2>&1 || make -C lib >/dev/null
fi
make -C lib install >/dev/null
make -C include install >/dev/null
cd "$HERE"

# config.mk consumed by the Makefile
cat > vendor/config.mk <<EOF
SSL_PREFIX := $SSL_PREFIX
CURLI := $HERE/vendor/curl-install
EOF

# reclaim space: keep only the .a needed for future relinks
rm -rf vendor/curl-$CURL_VER
printf 'SSL_PREFIX=%s\nCURLI=%s\n' "$SSL_PREFIX" "$HERE/vendor/curl-install" > vendor/done
echo "hch-vendor: done"
