#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-build}"
BUILD_TYPE="${2:-Release}"
TOOLCHAIN_REL="scripts/buildsystems/vcpkg.cmake"

resolve_vcpkg_root() {
    local candidates=()
    if [[ -n "${VCPKG_ROOT:-}" ]]; then
        candidates+=("${VCPKG_ROOT}")
    fi
    if command -v vcpkg >/dev/null 2>&1; then
        candidates+=("$(cd "$(dirname "$(command -v vcpkg)")" && pwd)")
    fi
    candidates+=(
        "${HOME}/vcpkg"
        "/opt/vcpkg"
        "/usr/local/vcpkg"
        "/c/vcpkg"
        "/c/tools/vcpkg"
    )

    for dir in "${candidates[@]}"; do
        if [[ -n "${dir}" && -f "${dir}/${TOOLCHAIN_REL}" ]]; then
            echo "${dir}"
            return 0
        fi
    done
    return 1
}

if ! RESOLVED_VCPKG="$(resolve_vcpkg_root)"; then
    echo "Error: Could not locate vcpkg toolchain (${TOOLCHAIN_REL})." >&2
    echo "Set VCPKG_ROOT or add vcpkg to PATH." >&2
    exit 1
fi

TOOLCHAIN_FILE="${RESOLVED_VCPKG}/${TOOLCHAIN_REL}"
if [[ "${BUILD_DIR}" != /* ]]; then
    BUILD_DIR="${REPO_ROOT}/${BUILD_DIR}"
fi

echo "Using vcpkg toolchain: ${TOOLCHAIN_FILE}"
cmake -S "${REPO_ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}"
cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}" --parallel
