#!/bin/bash

set -euo pipefail

export DEB_BUILD_MAINT_OPTIONS=hardening=+all
export DEB_CFLAGS_MAINT_APPEND=-fPIC

OPENSSL_4_1_1_SHA256=cb6a1080edd2f71fd0cf785d57df479fe67998aa166151f407cb50e50db8fc62
LIBRESSL_4_4_1_SHA256=290cdf1b53c086255dc302f118b98602a444e9ae6d11e9bfdd8c9b1b60aa3a22

flavor_regex() {
    case "$1" in
        openssl)   echo 'OpenSSL 4\.' ;;
        boringssl) echo 'BoringSSL' ;;
        aws-lc)    echo 'AWS-LC' ;;
        libressl)  echo 'LibreSSL' ;;
        *) echo "Unknown SSL flavor: $1" >&2; exit 1 ;;
    esac
}

build_ssl() {
    local flavor=$1
    local version=$2
    local prefix=$3
    local workdir

    if [ -f "$prefix/lib/libcrypto.a" ] && [ -f "$prefix/lib/libssl.a" ]; then
        echo "Using cached $flavor $version from $prefix"
        return
    fi

    workdir=$(mktemp -d)
    trap 'rm -rf "$workdir"' RETURN

    case "$flavor" in
        openssl)
            curl -fL --retry 3 --retry-delay 5 -sS \
                "https://github.com/openssl/openssl/releases/download/openssl-${version}/openssl-${version}.tar.gz" \
                -o "$workdir/openssl.tar.gz"
            echo "${OPENSSL_4_1_1_SHA256}  $workdir/openssl.tar.gz" \
                | sha256sum -c -
            tar -xzf "$workdir/openssl.tar.gz" -C "$workdir"
            (
                cd "$workdir/openssl-${version}"
                ./Configure no-shared no-tests no-docs -fPIC \
                    --prefix="$prefix" --libdir=lib
                make -s -j"$(nproc)"
                make -s install_sw
            )
            ;;
        libressl)
            curl -fL --retry 3 --retry-delay 5 -sS \
                "https://github.com/libressl/portable/releases/download/v${version}/libressl-${version}.tar.gz" \
                -o "$workdir/libressl.tar.gz"
            echo "${LIBRESSL_4_4_1_SHA256}  $workdir/libressl.tar.gz" \
                | sha256sum -c -
            tar -xzf "$workdir/libressl.tar.gz" -C "$workdir"
            (
                cd "$workdir/libressl-${version}"
                CFLAGS="-O2 -fPIC" ./configure --disable-shared \
                    --prefix="$prefix" --libdir="$prefix/lib"
                make -s -j"$(nproc)"
                make -s install
            )
            ;;
        boringssl)
            git clone --depth 1 --branch "$version" \
                https://github.com/google/boringssl "$workdir/boringssl"
            cmake -S "$workdir/boringssl" -B "$workdir/build" -G Ninja \
                -DCMAKE_BUILD_TYPE=Release \
                -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
                -DBUILD_TESTING=OFF \
                -DCMAKE_INSTALL_PREFIX="$prefix" \
                -DCMAKE_INSTALL_LIBDIR=lib
            cmake --build "$workdir/build" -j"$(nproc)"
            cmake --install "$workdir/build"
            ;;
        aws-lc)
            git clone --depth 1 --branch "$version" \
                https://github.com/aws/aws-lc "$workdir/aws-lc"
            cmake -S "$workdir/aws-lc" -B "$workdir/build" -G Ninja \
                -DCMAKE_BUILD_TYPE=Release \
                -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
                -DBUILD_TESTING=OFF \
                -DDISABLE_GO=ON \
                -DCMAKE_INSTALL_PREFIX="$prefix" \
                -DCMAKE_INSTALL_LIBDIR=lib
            cmake --build "$workdir/build" -j"$(nproc)"
            cmake --install "$workdir/build"
            ;;
        *)
            echo "Unknown SSL flavor: $flavor" >&2
            exit 1
            ;;
    esac
}

prepare_deps() {
    local cc_opt ld_opt
    cc_opt=$(dpkg-buildflags --get CFLAGS)
    ld_opt=$(dpkg-buildflags --get LDFLAGS)

    git clone --depth 1 https://github.com/bellard/quickjs
    CFLAGS="$cc_opt" LDFLAGS="$ld_opt" \
        make -C quickjs -j"$(nproc)" libquickjs.a

    git clone --depth 1 https://github.com/nginx/nginx nginx-source
    git clone --depth 1 https://github.com/nginx/nginx-tests
}

test_cli() {
    local flavor=$1
    local prefix=$2
    local regex cc_opt ld_opt ssl_ld

    regex=$(flavor_regex "$flavor")
    cc_opt="-I$prefix/include $(dpkg-buildflags --get CFLAGS)"
    ld_opt=$(dpkg-buildflags --get LDFLAGS)

    case "$flavor" in
        boringssl | aws-lc)
            ssl_ld="-L$prefix/lib -lcrypto -lstdc++ -lpthread"
            ;;
        openssl | libressl)
            ssl_ld="-L$prefix/lib -lcrypto -lpthread"
            ;;
    esac

    ./configure \
        --with-quickjs \
        --quickjs-inc="$PWD/quickjs" \
        --quickjs-lib="$PWD/quickjs/libquickjs.a -lm -ldl -lpthread" \
        --cc-opt="$cc_opt" \
        --ld-opt="$ssl_ld $ld_opt" \
        || { cat build/autoconf.err; exit 1; }

    grep -qE "$regex" build/njs_auto_config.h
    make -j"$(nproc)" njs

    test/js_test test/crypto.t.mjs test/webcrypto/
    test/js_test --binary='build/njs -n QuickJS -m' \
        test/crypto.t.mjs test/webcrypto/
}

run_prove() {
    rm -f .prove
    if ! TMPDIR=$(mktemp -d) \
        prove -v -j"$(nproc)" -Inginx-tests/lib --state=save "$@"; then
        TMPDIR=$(mktemp -d) TEST_NGINX_CATLOG=1 \
            prove -v -Inginx-tests/lib --state=failed || true
        return 1
    fi
}

test_nginx() {
    local flavor=$1
    local prefix=$2
    local regex cc_opt ld_opt

    regex=$(flavor_regex "$flavor")
    cc_opt="-I$prefix/include -I$PWD/quickjs $(dpkg-buildflags --get CFLAGS)"
    ld_opt="-L$prefix/lib -L$PWD/quickjs $(dpkg-buildflags --get LDFLAGS)"

    case "$flavor" in
        boringssl | aws-lc)
            ld_opt+=" -Wl,--no-as-needed -lstdc++ -lpthread"
            ;;
        openssl | libressl)
            ld_opt+=" -lpthread"
            ;;
    esac

    (
        cd nginx-source
        auto/configure \
            --prefix=/tmp \
            --with-http_ssl_module \
            --with-http_v2_module \
            --with-http_sub_module \
            --with-http_stub_status_module \
            --with-http_auth_request_module \
            --with-stream \
            --with-stream_ssl_module \
            --with-stream_ssl_preread_module \
            --with-threads \
            --with-compat \
            --with-debug \
            --add-module=../nginx \
            --with-cc-opt="$cc_opt" \
            --with-ld-opt="$ld_opt" \
            || { cat objs/autoconf.err; exit 1; }
        make -j"$(nproc)"
    )

    nginx-source/objs/nginx -V 2>&1 | grep -qE "$regex"

    if [ "$flavor" = "openssl" ] && [ -d "$prefix/bin" ]; then
        export PATH="$prefix/bin:$PATH"
    fi

    export TEST_NGINX_BINARY="$PWD/nginx-source/objs/nginx"
    export TEST_NGINX_VERBOSE=1
    ulimit -c unlimited

    local tests=(
        nginx/t/*crypto*.t
        nginx/t/*https*.t
        nginx/t/js_fetch_proxy_keepalive.t
        nginx/t/js_fetch_verify.t
    )

    run_prove "${tests[@]}"

    TEST_NGINX_GLOBALS_HTTP='js_engine qjs;' \
    TEST_NGINX_GLOBALS_STREAM='js_engine qjs;' \
        run_prove "${tests[@]}"
}

case "${1:-}" in
    build-ssl)  build_ssl "${2:?Missing flavor}" "${3:?Missing version}" "${4:?Missing prefix}" ;;
    prepare)    prepare_deps ;;
    test-cli)   test_cli "${2:?Missing flavor}" "${3:?Missing prefix}" ;;
    test-nginx) test_nginx "${2:?Missing flavor}" "${3:?Missing prefix}" ;;
    *) echo "Usage: $0 build-ssl|prepare|test-cli|test-nginx ..." >&2; exit 1 ;;
esac
