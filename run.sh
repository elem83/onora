#!/bin/sh
set -e

BUILD_DIR="build"
BIN="$BUILD_DIR/onora"

configure() {
  cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_CXX_COMPILER="${CXX:-clang++}"
}

build() {
  [ -f "$BUILD_DIR/build.ninja" ] || configure
  (cd build/ && ninja)
}

build_o3() {
  BUILD_DIR_O3="build_o3"
  [ -f "$BUILD_DIR_O3/build.ninja" ] || cmake -S . -B "$BUILD_DIR_O3" -G Ninja -DCMAKE_CXX_COMPILER="${CXX:-clang++}" -DCMAKE_CXX_FLAGS="-O3"
  (cd "$BUILD_DIR_O3" && ninja)
}

run() {
  build
  echo ""
  ./"$BIN"
}

lint() {
  [ -f "$BUILD_DIR/compile_commands.json" ] || configure
  find src -name '*.cpp' | xargs clang-tidy -p "$BUILD_DIR" --fix
}

fomt() {
  clang-format src/**/**.{h,cpp} -i
}

clean() {
  rm -rf "$BUILD_DIR"
  echo "Cleaned."
}

case "${1:-run}" in
  build)      build ;;
  build_o3)   build_o3 ;;
  run)        run ;;
  lint)       lint ;;
  fmt)        fomt ;;
  clean)      clean ;;
  configure)  configure ;;
  *)
    echo "Usage: $0 {build|build_o3|run|lint|fmt|clean|configure}"
    exit 1
    ;;
esac
