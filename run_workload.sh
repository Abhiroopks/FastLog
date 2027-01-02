#!/bin/bash
set -euo pipefail

BUILD_TYPE="RelWithDebInfo"
BUILD_DIR="build/relwithdebinfo"
BUILD_ONLY=false
WORKLOAD_ARGS=()

print_usage() {
    cat <<EOF
Usage: $0 [script-options] [--] [workload-options]

Script options:
  release, --release               Build with Release config (build/release)
  relwithdebinfo, --relwithdebinfo Build with RelWithDebInfo config (build/relwithdebinfo, default)
  -c, --config <type>              Build config: release | relwithdebinfo
  --build-only                     Build FastLogWorkload without running it
  -h, --help                       Show this help message

All other options (or anything after --) are passed to FastLogWorkload.
EOF
}

set_config() {
    case "${1,,}" in
        release)
            BUILD_TYPE="Release"
            BUILD_DIR="build/release"
            ;;
        relwithdebinfo)
            BUILD_TYPE="RelWithDebInfo"
            BUILD_DIR="build/relwithdebinfo"
            ;;
        *)
            echo "Unknown build config: '$1' (expected 'release' or 'relwithdebinfo')" >&2
            exit 1
            ;;
    esac
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        release|--release)
            set_config "release"
            shift
            ;;
        relwithdebinfo|--relwithdebinfo)
            set_config "relwithdebinfo"
            shift
            ;;
        -c|--config)
            if [[ $# -lt 2 ]]; then
                echo "Missing value for $1" >&2
                exit 1
            fi
            set_config "$2"
            shift 2
            ;;
        --build-only)
            BUILD_ONLY=true
            shift
            ;;
        -h|--help)
            print_usage
            exit 0
            ;;
        --)
            shift
            WORKLOAD_ARGS+=("$@")
            break
            ;;
        *)
            WORKLOAD_ARGS+=("$1")
            shift
            ;;
    esac
done

echo "Building FastLogWorkload ($BUILD_TYPE) in $BUILD_DIR..."
cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DBUILD_TESTING=ON
cmake --build "$BUILD_DIR" --target FastLogWorkload --parallel

if [[ "$BUILD_ONLY" == false ]]; then
    rm -f *.log
    "./$BUILD_DIR/test/FastLogWorkload" "${WORKLOAD_ARGS[@]+"${WORKLOAD_ARGS[@]}"}"
fi
