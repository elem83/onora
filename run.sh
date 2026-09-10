#!/bin/sh
set -e

BUILD_DIR="${BUILD_DIR:-build_o3}"

configure() {
  set -- -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_CXX_COMPILER="${CXX:-clang++}" -DCMAKE_CXX_FLAGS="-O3" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
  if command -v ccache >/dev/null 2>&1; then
    echo "[configure] ccache: enabled ($(command -v ccache))"
    set -- "$@" -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
  else
    echo "[configure] ccache: not found - disabled"
  fi
  if command -v mold >/dev/null 2>&1; then
    if echo 'int main(){}' | "${CXX:-clang++}" -fuse-ld=mold -x c++ - -o /dev/null 2>/dev/null; then
      echo "[configure] mold: enabled ($(command -v mold) -fuse-ld=mold)"
      set -- "$@" -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=mold" -DCMAKE_SHARED_LINKER_FLAGS="-fuse-ld=mold" -DCMAKE_MODULE_LINKER_FLAGS="-fuse-ld=mold"
    else
      echo "[configure] mold: found but -fuse-ld=mold not supported by ${CXX:-clang++}"
    fi
  else
    echo "[configure] mold: not found - disabled"
  fi
  cmake "$@"
}

build() {
  [ -f "$BUILD_DIR/build.ninja" ] || configure
  if [ -n "${1:-}" ]; then
    (cd "$BUILD_DIR" && ninja "$1")
  else
    (cd "$BUILD_DIR" && ninja)
  fi
  cp "$BUILD_DIR/compile_commands.json" .
}

run() {
  _target="${1:-runtime_sponza}"
  build "$_target"
  echo ""
  ./"$BUILD_DIR/$_target"
}

lint() {
  [ -f "$BUILD_DIR/compile_commands.json" ] || configure
  _root_abs="$(cd "$(dirname "$0")" && pwd)/"
  set +e
  run-clang-tidy \
    -p "$BUILD_DIR" \
    -header-filter="$_root_abs(src|apps|games)/" \
    -warnings-as-errors='*' \
    src/**/*.cpp apps/**/*.cpp games/**/*.cpp 2>&1
  status=$?
  set -e
  if [ "$status" -eq 0 ]; then
    echo "lint: PASS"
  else
    echo "lint: FAIL"
  fi
  return "$status"
}

fmt() {
  clang-format -i $(find src apps games -type f \( -name '*.h' -o -name '*.cpp' \))
}
fomt() { fmt; }

export_game() {
  _game="${1:-}"
  if [ -z "$_game" ]; then
    _avail=$(grep -o 'add_executable([^ )]*' CMakeLists.txt 2>/dev/null | sed 's/add_executable(//' | sed 's/^runtime_//' | tr '\n' ' ' | sed 's/ $//')
    echo "Usage: $0 export <game>"
    echo "Available games: ${_avail:-sponza cubes chase editor}"
    exit 1
  fi
  if [ "$_game" = "editor" ]; then
    _target="editor"
  else
    _target="runtime_$_game"
  fi
  _dist="dist/$_game"
  if ! grep -q "add_executable($_target[ )]" CMakeLists.txt 2>/dev/null; then
    if grep -q "add_executable($_game[ )]" CMakeLists.txt 2>/dev/null; then
      _target="$_game"
    else
      _avail=$(grep -o 'add_executable([^ )]*' CMakeLists.txt 2>/dev/null | sed 's/add_executable(//' | sed 's/^runtime_//' | tr '\n' ' ' | sed 's/ $//')
      echo "Unknown game: $_game (available: ${_avail:-sponza cubes chase editor})"
      exit 1
    fi
  fi
  echo "[export] $_game -> $_dist"
  build "$_target"
  [ -f "$BUILD_DIR/build.ninja" ] || configure
  (cd "$BUILD_DIR" && ninja shaders) >/dev/null
  rm -rf "$_dist"
  mkdir -p "$_dist/shaders/ffx" "$_dist/assets"
  echo "[stage] copy exe"
  cp "$BUILD_DIR/$_target" "$_dist/"
  chmod +x "$_dist/$_target"
  echo "[stage] copy assets"
  cp -r assets/* "$_dist/assets/"
  echo "[stage] copy shaders"
  cp "$BUILD_DIR/shaders"/*.spv "$_dist/shaders/" 2>/dev/null || true
  if [ -d "$BUILD_DIR/shaders/ffx" ]; then
    cp "$BUILD_DIR/shaders/ffx"/*.spv "$_dist/shaders/ffx/" 2>/dev/null || true
  fi
  _count_assets=$(find "$_dist/assets" -type f | wc -l)
  _count_shaders=$(find "$_dist/shaders" -type f | wc -l)
  echo "[export] done $_dist (assets: $_count_assets files, shaders: $_count_shaders files)"
  if command -v zip >/dev/null 2>&1; then
    (cd "$_dist" && zip -qr "game.pak" assets shaders >/dev/null && echo "[pak] $_dist/game.pak created")
  fi
}

clean() {
  rm -rf "$BUILD_DIR" dist
  echo "Cleaned."
}

case "${1:-run}" in
  build)      build "${2:-}" ;;
  run)        run "${2:-runtime_sponza}" ;;
  lint)       lint ;;
  fmt)        fmt ;;
  clean)      clean ;;
  configure)  configure ;;
  editor)     run editor ;;
  export)     export_game "${2:-}" ;;
  *)
    echo "Usage: $0 {build [target]|run [target]|editor|export <game>|lint|fmt|clean|configure}"
    echo "  targets: editor, runtime_sponza, runtime_cubes, runtime_chase, onora_core, shaders"
    exit 1
    ;;
esac
