#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

cmake -S "${ROOT_DIR}/compiler" -B "${ROOT_DIR}/compiler/cmake-build-debug" -DCMAKE_BUILD_TYPE=Debug
cmake --build "${ROOT_DIR}/compiler/cmake-build-debug" --parallel

cmake -S "${ROOT_DIR}/cli" -B "${ROOT_DIR}/cli/cmake-build-debug" -DCMAKE_BUILD_TYPE=Debug
ASAN_OPTIONS=detect_leaks=0 cmake --build "${ROOT_DIR}/cli/cmake-build-debug" --parallel
