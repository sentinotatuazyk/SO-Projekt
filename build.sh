#!/bin/bash
set -e

CMAKE_ARGS=(-B build)

if command -v rustup >/dev/null 2>&1; then
    CMAKE_ARGS+=(
        -DBUILD_TUI=ON
        -DRust_COMPILER="$(rustup which rustc)"
        -DRust_CARGO="$(rustup which cargo)"
    )
fi

cmake "${CMAKE_ARGS[@]}"
cmake --build build -j

cat << 'EOF' > run.sh
#!/bin/bash
cd build || exit 1
./dyrektor "$@"
EOF

chmod +x run.sh

