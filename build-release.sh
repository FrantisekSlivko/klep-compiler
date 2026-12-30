#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

cmake -S "${ROOT_DIR}/compiler" -B "${ROOT_DIR}/compiler/cmake-build-release" -DCMAKE_BUILD_TYPE=Release
cmake --build "${ROOT_DIR}/compiler/cmake-build-release" --parallel

cmake -S "${ROOT_DIR}/cli" -B "${ROOT_DIR}/cli/cmake-build-release" -DCMAKE_BUILD_TYPE=Release
cmake --build "${ROOT_DIR}/cli/cmake-build-release" --parallel
