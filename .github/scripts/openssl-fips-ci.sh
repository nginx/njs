#!/bin/bash

set -euo pipefail

OPENSSL_VERSION=3.5.5
OPENSSL_SHA256=b28c91532a8b65a1f983b4c28b7488174e4a01008e29ce8e69bd789f28bc2a89

build_openssl() {
    local prefix=$1
    local workdir

    workdir=$(mktemp -d)
    trap 'rm -rf "$workdir"' RETURN

    curl -fL --retry 3 --retry-delay 5 -sS \
        "https://github.com/openssl/openssl/releases/download/openssl-${OPENSSL_VERSION}/openssl-${OPENSSL_VERSION}.tar.gz" \
        -o "$workdir/openssl.tar.gz"
    echo "${OPENSSL_SHA256}  $workdir/openssl.tar.gz" | sha256sum -c -

    tar -xzf "$workdir/openssl.tar.gz" -C "$workdir"

    (
        cd "$workdir/openssl-${OPENSSL_VERSION}"
        ./Configure enable-fips no-tests no-docs \
            --prefix="$prefix" --libdir=lib \
            "-Wl,-rpath,$prefix/lib"
        make -s -j"$(nproc)"
        make -s install_sw install_ssldirs install_fips
    )

    cat > "$prefix/ssl/openssl-fips.cnf" <<EOF
openssl_conf = openssl_init

.include $prefix/ssl/fipsmodule.cnf

[openssl_init]
providers = provider_sect
alg_section = algorithm_sect

[provider_sect]
fips = fips_sect
default = default_sect

[default_sect]
activate = 1

[algorithm_sect]
default_properties = fips=yes
EOF

    cat > "$prefix/ssl/openssl-fips-strict.cnf" <<EOF
openssl_conf = openssl_init

.include $prefix/ssl/fipsmodule.cnf

[openssl_init]
providers = provider_sect
alg_section = algorithm_sect

[provider_sect]
fips = fips_sect
base = base_sect

[base_sect]
activate = 1

[algorithm_sect]
default_properties = fips=yes
EOF

    OPENSSL_MODULES="$prefix/lib/ossl-modules" \
    OPENSSL_CONF="$prefix/ssl/openssl-fips.cnf" \
        "$prefix/bin/openssl" list -providers | grep -q "OpenSSL FIPS Provider"

    OPENSSL_MODULES="$prefix/lib/ossl-modules" \
    OPENSSL_CONF="$prefix/ssl/openssl-fips-strict.cnf" \
        "$prefix/bin/openssl" list -providers | grep -q "OpenSSL FIPS Provider"
}

case "${1:-}" in
    build) build_openssl "${2:?Missing install prefix}" ;;
    *) echo "Usage: $0 build <prefix>" >&2; exit 1 ;;
esac
