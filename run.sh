#!/bin/sh
set -e

BUILD_DIR="${BUILD_DIR:-build_o3}"
BIN="$BUILD_DIR/onora"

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
  (cd "$BUILD_DIR" && ninja)
  cp "$BUILD_DIR/compile_commands.json" .
}

run() {
  build
  echo ""
  ./"$BIN"
}

lint() {
  [ -f "$BUILD_DIR/compile_commands.json" ] || configure
  _src_abs="$(cd "$(dirname "$0")" && pwd)/src/"
  set +e
  run-clang-tidy \
    -p "$BUILD_DIR" \
    -header-filter="$_src_abs" \
    -warnings-as-errors='*' \
    src/**/*.cpp 2>&1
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
  clang-format -i $(find src -name '*.h' -o -name '*.cpp')
}
fomt() { fmt; }

clean() {
  rm -rf "$BUILD_DIR"
  echo "Cleaned."
}

case "${1:-run}" in
  build)      build ;;
  run)        run ;;
  lint)       lint ;;
  fmt)        fmt ;;
  clean)      clean ;;
  configure)  configure ;;
  *)
    echo "Usage: $0 {build|build_o3|run|lint|fmt|clean|configure}"
    exit 1
    ;;
esac
