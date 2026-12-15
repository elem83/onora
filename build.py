#!/usr/bin/env python3

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build"


def sh(cmd, env=None):
    print(">", " ".join(map(str, cmd)))
    return subprocess.call(cmd, env=env)


def cmake(*defines):
    generator = "Ninja" if shutil.which("ninja") else "Unix Makefiles"
    args = [
        "cmake",
        "-B",
        str(BUILD),
        "-G",
        generator,
        "-DCMAKE_BUILD_TYPE=" + ("Debug" if not ARGS.release else "RelWithDebInfo"),
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DCMAKE_CXX_COMPILER=clang++",
    ]
    args += [f"-D{k}={v}" for k, v in defines]
    return sh(args)


def main():
    if ARGS.clean:
        shutil.rmtree(BUILD, ignore_errors=True)
        print(">> cleaned")
        return 0

    flags = {
        "ONORA_LINT": "ON" if ARGS.lint else "OFF",
        "ONORA_FORMAT": "ON" if ARGS.format else "OFF",
        "ONORA_IWYU": "ON" if ARGS.iwyu else "OFF",
        "ONORA_CPPCHECK": "ON" if ARGS.cppcheck else "OFF",
        "ONORA_ASAN": "ON" if ARGS.asan else "OFF",
        "ONORA_TSAN": "ON" if ARGS.tsan else "OFF",
        "ONORA_MSAN": "ON" if ARGS.msan else "OFF",
    }

    if cmake(*flags.items()) != 0:
        return 1

    build_cmd = ["cmake", "--build", str(BUILD)]
    if ARGS.target:
        build_cmd += ["--target", ARGS.target]
    if sh(build_cmd) != 0:
        return 1

    if ARGS.run:
        exe = BUILD / (ARGS.target or "onora_editor")
        env = os.environ.copy()
        if ARGS.asan:
            env.setdefault("ASAN_OPTIONS", "detect_leaks=1:halt_on_error=0")
        if ARGS.tsan:
            env.setdefault("TSAN_OPTIONS", "halt_on_error=0")
        if ARGS.msan:
            env.setdefault("MSAN_OPTIONS", "halt_on_error=0")
        return sh([str(exe), *ARGS.app_args], env=env)
    return 0


p = argparse.ArgumentParser()
p.add_argument("-r", "--run", action="store_true", help="run after build")
p.add_argument("-t", "--target", default="", help="target to build/run (default: onora_editor)")
p.add_argument("--release", action="store_true", help="RelWithDebInfo instead of Debug")
p.add_argument("--lint", action="store_true", help="clang-tidy")
p.add_argument("--format", action="store_true", help="clang-format (in-place)")
p.add_argument("--iwyu", action="store_true", help="include-what-you-use")
p.add_argument("--cppcheck", action="store_true", help="cppcheck")
p.add_argument("--asan", action="store_true", help="AddressSanitizer + UBSan")
p.add_argument("--tsan", action="store_true", help="ThreadSanitizer")
p.add_argument("--msan", action="store_true", help="MemorySanitizer")
p.add_argument("--clean", action="store_true", help="rm -rf build/")
p.add_argument("app_args", nargs=argparse.REMAINDER, help="arguments forwarded to the executable")
ARGS = p.parse_args()

sys.exit(main())
