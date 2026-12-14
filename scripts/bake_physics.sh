#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TOOL="${GLTF_PHYSICS_BAKE:-$ROOT/build/gltf_physics_bake}"

if [[ ! -x "$TOOL" ]]; then
    echo "error: '$TOOL' not found or not executable; build first (python3 build.py)" >&2
    exit 1
fi

if [[ $# -eq 0 ]]; then
    set -- assets/scenes/intel-sponza/scene.gltf
fi

cd "$ROOT"
exec "$TOOL" "$@"
