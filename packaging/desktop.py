"""Build and smoke-test one native Windows or macOS release package."""

import hashlib
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "release"
WINDOWS = sys.platform == "win32"
QT_VERSION = "6.10.3"
SDK_VERSION = "0.24.0"
SDK_SHA256 = "b0cccf68c91b278f14c1b915e478a8691af8883bd094c3fbef918bcacd64df0d"


def run(*argv, **kwargs):
    print("+", *argv, flush=True)
    subprocess.run(argv, check=True, **kwargs)


def install_qt(work):
    host, arch, tool = (
        ("windows", "win64_msvc2022_64", "windeployqt.exe")
        if WINDOWS else ("mac", "clang_64", "macdeployqt")
    )
    sdk = work / "qt"
    run(sys.executable, "-m", "aqt", "install-qt", host, "desktop", QT_VERSION, arch,
        "--modules", "qtwebsockets", "--outputdir", sdk, cwd=work)
    deploy, = (sdk / QT_VERSION).glob(f"*/bin/{tool}")
    # Keep optional database client dependencies out of the bundle. This is
    # the isolated copy of Qt in the build's temporary directory.
    drivers = deploy.parent.parent / "plugins/sqldrivers"
    for driver in drivers.glob("*.dll" if WINDOWS else "*.dylib"):
        if "qsqlite" not in driver.name.lower():
            driver.rename(work / driver.name)
    return deploy


def freeze_worker(work, arch):
    # Keep Qt's downloader and the runner's installed Python packages out of the worker.
    venv = work / "venv"
    run(sys.executable, "-m", "venv", venv)
    python = venv / ("Scripts/python.exe" if WINDOWS else "bin/python")
    pip = (python, "-m", "pip", "--isolated", "--disable-pip-version-check")
    run(*pip, "download", "--no-deps", "--only-binary=:all:", "-d", work,
        f"polymarket-client=={SDK_VERSION}")
    wheel = work / f"polymarket_client-{SDK_VERSION}-py3-none-any.whl"
    if hashlib.sha256(wheel.read_bytes()).hexdigest() != SDK_SHA256:
        raise RuntimeError("Unexpected Polymarket SDK wheel")
    run(*pip, "install", wheel, "pyinstaller==6.22.3")
    run(*pip, "check")
    # Keep console mode for the Qt worker's stdin/stdout pipes. The SDK
    # discovers hash backends at runtime and queries distribution metadata.
    # Freeze just the approved entry point, isolated from the checkout.
    shutil.copyfile(ROOT / "signer.py", work / "signer.py")
    run(python, "-m", "PyInstaller", "--noconfirm", "--clean", "--onedir", "--console",
        "--noupx", "--name", "polybook-worker", "--collect-all", "polymarket",
        "--recursive-copy-metadata", "polymarket-client",
        "--collect-submodules", "eth_hash.backends", "--collect-submodules", "eth_keys.backends",
        "--collect-data", "eth_utils", "--collect-data", "certifi",
        *([] if WINDOWS else ["--target-arch", arch]), "signer.py", cwd=work)
    return work / "dist/polybook-worker"


def smoke_test(app, worker):
    # No wallet, market URL or credentials. Test only the staged application.
    env = os.environ.copy()
    for key in ("QT_PLUGIN_PATH", "QML_IMPORT_PATH", "QML2_IMPORT_PATH", "PYTHONHOME",
                "PYTHONPATH", "DYLD_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH"):
        env.pop(key, None)
    if WINDOWS:
        env["QT_QPA_PLATFORM"] = "offscreen"
        # os.environ.copy() is a plain dict with upper-case keys on Windows.
        system_root = Path(env["SYSTEMROOT"])
        env["PATH"] = os.pathsep.join([str(system_root), str(system_root / "System32")])
    else:
        env["QT_QPA_PLATFORM"] = "cocoa"
        env["PATH"] = "/usr/bin:/bin:/usr/sbin:/sbin"
    env["QT_QUICK_BACKEND"] = "software"
    env["QML_DISABLE_DISK_CACHE"] = "1"
    for program in (worker, app):
        run(program, "--self-test", env=env, cwd=app.parent, timeout=90, stdin=subprocess.DEVNULL)


def include_docs(stage):
    (stage / "docs").mkdir()
    screenshots = [f"docs/{view}-{lang}.png" for view in ("books", "pair", "scanner")
                   for lang in ("en", "ru", "zh-CN")]
    for name in ("README.md", "README.ru.md", "README.zh-CN.md", "docs/BUILD.md", *screenshots):
        source = ROOT / name
        if source.is_symlink() or not source.is_file():
            raise ValueError(f"Expected regular documentation file: {name}")
        shutil.copyfile(source, stage / name)


def windows(build, deploy, worker, version):
    stage = build / "package/Polymarket_MM"
    stage.mkdir(parents=True)
    exe = stage / "pmarbitrage.exe"
    shutil.copy2(build / "Release/pmarbitrage.exe", exe)
    run(deploy, "--release", "--qmldir", ROOT / "ui", "--no-compiler-runtime",
        "--include-plugins", "qoffscreen,qschannelbackend", exe)
    # A portable ZIP needs the app-local release CRT, not a redistributable installer.
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    vs = subprocess.check_output(
        [vswhere, "-latest", "-products", "*", "-version", "[17.0,18.0)",
         "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-property", "installationPath", "-utf8"], encoding="utf-8").strip()
    candidates = (Path(vs) / "VC/Redist/MSVC").glob("*/x64/Microsoft.VC143.CRT")
    crt = max((path for path in candidates if re.fullmatch(r"\d+(?:\.\d+)+", path.parent.parent.name)),
              key=lambda path: tuple(map(int, path.parent.parent.name.split("."))))
    for dll in crt.glob("*.dll"):
        shutil.copy2(dll, stage)
    for dependency in ("vcruntime140.dll", "msvcp140.dll", "platforms/qwindows.dll",
                       "platforms/qoffscreen.dll", "tls/qschannelbackend.dll"):
        if not (stage / dependency).is_file():
            raise FileNotFoundError(dependency)
    shutil.copytree(worker, stage / "worker")
    include_docs(stage)
    smoke_test(exe, stage / "worker/polybook-worker.exe")
    shutil.make_archive(str(OUT / f"Polymarket_MM-{version}-Windows-x64"), "zip",
                        root_dir=stage.parent, base_dir=stage.name)


def macos(build, deploy, worker, version, arch):
    stage = build / "package"
    app = stage / "pmarbitrage.app"
    shutil.copytree(build / "pmarbitrage.app", app, symlinks=True)
    # Resolve Qt imports before adding the independent Python runtime.
    run(deploy, app, f"-qmldir={ROOT / 'ui'}", "-codesign=-")
    app = app.rename(stage / "PM Arbitrage.app")
    contents = app / "Contents"
    helpers = contents / "Helpers/worker"
    shutil.copytree(worker, helpers, symlinks=True)
    # Keep package metadata and Python data outside the code-only Helpers
    # directory, preserving the relative path expected by PyInstaller.
    (helpers / "_internal").rename(contents / "Resources/worker-runtime")
    (helpers / "_internal").symlink_to("../../Resources/worker-runtime", target_is_directory=True)
    # PyInstaller has already signed its nested Mach-O files. Re-seal the
    # outer bundle ad hoc. This is not Developer ID signing or notarization.
    run("codesign", "--force", "--sign", "-", "--timestamp=none", app)
    run("codesign", "--verify", "--verbose=2", app)
    smoke_test(contents / "MacOS/pmarbitrage", helpers / "polybook-worker")
    include_docs(stage)
    (stage / "Applications").symlink_to("/Applications", target_is_directory=True)
    image = OUT / f"Polymarket_MM-{version}-macOS-{arch}.dmg"
    run("hdiutil", "create", "-volname", "PM Arbitrage", "-srcfolder", stage,
        "-format", "UDZO", "-ov", image)
    run("hdiutil", "verify", image)


def main():
    if sys.platform not in {"darwin", "win32"}:
        raise SystemExit("Use packaging/arch.sh on Arch Linux")
    version = (ROOT / "VERSION.txt").read_text(encoding="ascii").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise SystemExit("Expected a numeric release version")
    arch = platform.machine().lower().replace("amd64", "x86_64")
    if arch not in ({"x86_64"} if WINDOWS else {"arm64", "x86_64"}):
        raise SystemExit(f"Unsupported architecture {arch}")
    OUT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="pmm-") as workdir:
        work = Path(workdir)
        build = work / "app"
        deploy = install_qt(work)
        options = (["-G", "Visual Studio 17 2022", "-A", "x64"] if WINDOWS else
                   ["-G", "Unix Makefiles", f"-DCMAKE_OSX_ARCHITECTURES={arch}",
                    "-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0"])
        run("cmake", "-S", ROOT, "-B", build, "-DBUILD_TESTING=OFF", "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_PREFIX_PATH={deploy.parent.parent}", *options)
        run("cmake", "--build", build, "--config", "Release", "--parallel", "3")
        worker = freeze_worker(work, arch)
        if WINDOWS:
            windows(build, deploy, worker, version)
        else:
            macos(build, deploy, worker, version, arch)


if __name__ == "__main__":
    main()
