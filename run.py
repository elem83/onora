import os
import re
import shutil
import subprocess
import sys
import glob as globmod
from pathlib import Path

BUILD_DIR = os.environ.get("BUILD_DIR", "build_o3")
DEBUG_BUILD_DIR = os.environ.get("DEBUG_BUILD_DIR", "build")
ROOT = Path(__file__).resolve().parent
BUILD = ROOT / BUILD_DIR
DEBUG_BUILD = ROOT / DEBUG_BUILD_DIR


def run(cmd, cwd=None, **kwargs):
    print(f"  $ {cmd}" if isinstance(cmd, str) else f"  $ {' '.join(cmd)}")
    return subprocess.run(cmd, shell=isinstance(cmd, str), cwd=cwd or ROOT, **kwargs)


def configure(debug=False):
    build_dir = DEBUG_BUILD_DIR if debug else BUILD_DIR
    cmake_args = [
        "-S", ".",
        "-B", build_dir,
        "-G", "Ninja",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
    ]
    if debug:
        cmake_args.append("-DCMAKE_BUILD_TYPE=Debug")
    else:
        cmake_args.append("-DCMAKE_CXX_FLAGS=-O3")

    cxx = os.environ.get("CXX")
    if cxx:
        cmake_args.append(f"-DCMAKE_CXX_COMPILER={cxx}")
    elif sys.platform != "win32":
        cmake_args.append("-DCMAKE_CXX_COMPILER=clang++")

    if shutil.which("ccache"):
        print(f"[configure] ccache: enabled ({shutil.which('ccache')})")
        cmake_args += [
            "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache",
            "-DCMAKE_C_COMPILER_LAUNCHER=ccache",
        ]
    else:
        print("[configure] ccache: not found - disabled")

    if sys.platform != "win32" and shutil.which("mold"):
        cxx_bin = cxx or "clang++"
        try:
            subprocess.run(
                f"echo 'int main(){{}}' | {cxx_bin} -fuse-ld=mold -x c++ - -o /dev/null",
                shell=True, capture_output=True, timeout=10
            )
            print(f"[configure] mold: enabled ({shutil.which('mold')} -fuse-ld=mold)")
            cmake_args += [
                "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=mold",
                "-DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=mold",
                "-DCMAKE_MODULE_LINKER_FLAGS=-fuse-ld=mold",
            ]
        except Exception:
            print(f"[configure] mold: found but -fuse-ld=mold not supported by {cxx_bin}")
    else:
        if sys.platform != "win32":
            print("[configure] mold: not found - disabled")

    return run(["cmake"] + cmake_args)


def build(target=None, debug=False):
    build_path = DEBUG_BUILD if debug else BUILD
    if not (build_path / "build.ninja").exists():
        configure(debug)
    ninja_args = ["ninja"]
    if target:
        ninja_args.append(target)
    run(ninja_args, cwd=build_path)
    src = build_path / "compile_commands.json"
    dst = ROOT / "compile_commands.json"
    if src.exists():
        shutil.copy2(src, dst)


def run_target(target="runtime_sponza"):
    build(target)
    print()
    exe = BUILD / target
    if sys.platform == "win32":
        exe = exe.with_suffix(".exe")
    run(str(exe))


def lint():
    if not (BUILD / "compile_commands.json").exists():
        configure()
    if sys.platform == "win32":
        print("lint: run-clang-tidy is not available on Windows")
        print("  Use WSL or a Linux VM for linting.")
        return
    root_abs = str(ROOT) + "/"
    srcs = (
        globmod.glob("src/**/*.cpp", recursive=True)
        + globmod.glob("apps/**/*.cpp", recursive=True)
        + globmod.glob("games/**/*.cpp", recursive=True)
    )
    result = subprocess.run(
        [
            "run-clang-tidy",
            "-p", BUILD_DIR,
            f"-header-filter={root_abs}(src|apps|games)/",
            "-warnings-as-errors=*",
        ] + srcs,
        cwd=ROOT,
    )
    if result.returncode == 0:
        print("lint: PASS")
    else:
        print("lint: FAIL")
    return result.returncode


def fmt():
    srcs = []
    for d in ["src", "apps", "games"]:
        srcs += globmod.glob(f"{d}/**/*.h", recursive=True)
        srcs += globmod.glob(f"{d}/**/*.cpp", recursive=True)
    if not srcs:
        print("fmt: no source files found")
        return
    run(["clang-format", "-i"] + srcs)


def get_available_games():
    cmake = (ROOT / "CMakeLists.txt").read_text()
    targets = re.findall(r"add_executable\((\S+)", cmake)
    games = []
    for t in targets:
        if t.startswith("runtime_"):
            games.append(t.removeprefix("runtime_"))
        elif t not in ("onora_core",):
            games.append(t)
    return games


def export_game(game=""):
    if not game:
        avail = " ".join(get_available_games())
        print(f"Usage: {sys.argv[0]} export <game>")
        print(f"Available games: {avail or 'sponza cubes chase editor'}")
        sys.exit(1)

    if game == "editor":
        target = "editor"
    else:
        target = f"runtime_{game}"

    cmake = (ROOT / "CMakeLists.txt").read_text()
    if not re.search(rf"add_executable\({re.escape(target)}[\s)]", cmake):
        if re.search(rf"add_executable\({re.escape(game)}[\s)]", cmake):
            target = game
        else:
            avail = " ".join(get_available_games())
            print(f"Unknown game: {game} (available: {avail or 'sponza cubes chase editor'})")
            sys.exit(1)

    dist = ROOT / "dist" / game
    print(f"[export] {game} -> {dist}")
    build(target)
    if not (BUILD / "build.ninja").exists():
        configure()
    run(["ninja", "shaders"], cwd=BUILD)
    if dist.exists():
        shutil.rmtree(dist)
    (dist / "shaders" / "ffx").mkdir(parents=True, exist_ok=True)
    (dist / "assets").mkdir(parents=True, exist_ok=True)

    print("[stage] copy exe")
    exe_src = BUILD / target
    if sys.platform == "win32":
        exe_src = exe_src.with_suffix(".exe")
    shutil.copy2(exe_src, dist)

    print("[stage] copy assets")
    assets_src = ROOT / "assets"
    if assets_src.is_dir():
        shutil.copytree(assets_src, dist / "assets", dirs_exist_ok=True)

    print("[stage] copy shaders")
    for spv in (BUILD / "shaders").glob("*.spv"):
        shutil.copy2(spv, dist / "shaders")
    ffx_dir = BUILD / "shaders" / "ffx"
    if ffx_dir.is_dir():
        for spv in ffx_dir.glob("*.spv"):
            shutil.copy2(spv, dist / "shaders" / "ffx")

    count_assets = sum(1 for _ in (dist / "assets").rglob("*") if _.is_file())
    count_shaders = sum(1 for _ in (dist / "shaders").rglob("*") if _.is_file())
    print(f"[export] done {dist} (assets: {count_assets} files, shaders: {count_shaders} files)")

    if shutil.which("zip"):
        run(["zip", "-qr", "game.pak", "assets", "shaders"], cwd=dist)
        print(f"[pak] {dist / 'game.pak'} created")


def clean():
    if BUILD.exists():
        shutil.rmtree(BUILD)
    dist = ROOT / "dist"
    if dist.exists():
        shutil.rmtree(dist)
    print("Cleaned.")


def main():
    if len(sys.argv) < 2:
        cmd = "run"
    else:
        cmd = sys.argv[1]

    arg = sys.argv[2] if len(sys.argv) > 2 else None

    commands = {
        "build": lambda: build(arg),
        "build_debug": lambda: build(arg, debug=True),
        "run": lambda: run_target(arg or "runtime_sponza"),
        "editor": lambda: run_target("editor"),
        "lint": lint,
        "fmt": fmt,
        "clean": clean,
        "configure": configure,
        "export": lambda: export_game(arg or ""),
    }

    if cmd in commands:
        result = commands[cmd]()
        if result is not None and result != 0:
            sys.exit(1)
    else:
        print(f"Usage: {sys.argv[0]} {{build [target]|build_debug [target]|run [target]|editor|export <game>|lint|fmt|clean|configure}}")
        print("  targets: editor, runtime_sponza, runtime_cubes, runtime_chase, onora_core, shaders")
        sys.exit(1)


if __name__ == "__main__":
    main()
