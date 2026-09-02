#!/bin/sh
set -e

BUILD_DIR="build_o3"
BIN="$BUILD_DIR/onora"

configure() {
  cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_CXX_COMPILER="${CXX:-clang++}" -DCMAKE_CXX_FLAGS="-O3" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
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
  clang-tidy -p "$BUILD_DIR" --fix -header-filter='src/.*' src/**/*.cpp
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
    echo "Usage: $0 {build|build_o3|run|lint|fmt|clean|configure}"
    exit 1
    ;;
esac
