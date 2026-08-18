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
  run)        run ;;
  lint)       lint ;;
  fmt)        fomt ;;
  clean)      clean ;;
  configure)  configure ;;
  *)
    echo "Usage: $0 {build|run|lint|fmt|clean|configure}"
    exit 1
    ;;
esac
