"""Stage the Windows Release executables, cases, imports and notices from one desktop build."""
import argparse
import json
from pathlib import Path
import re
import shutil
import tempfile
import zipfile

from notices import collect, compiled_inputs
from runtime import copy_runtime, sha256


def write_json(path, value):
    path.write_bytes((json.dumps(value, indent=2, sort_keys=True) + "\n").encode())


def create_archive(stage, archive):
    # Fixed member order, mode and DOS epoch make identical trees produce identical archives.
    if archive.exists() or archive.is_relative_to(stage):
        raise ValueError("Archive requires a new path outside the stage")
    archive.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=archive.parent) as tmp:
        partial = Path(tmp) / "package.zip"
        with zipfile.ZipFile(partial, "x") as out:
            for path in sorted(p for p in stage.rglob("*") if p.is_file()):
                member = zipfile.ZipInfo(path.relative_to(stage).as_posix(), (1980, 1, 1, 0, 0, 0))
                member.create_system = 3
                member.external_attr = 0o100644 << 16
                out.writestr(member, path.read_bytes(), compress_type=zipfile.ZIP_DEFLATED,
                             compresslevel=6)
        partial.rename(archive)
    archive.with_name(archive.name + ".sha256").write_text(
        f"{sha256(archive)}  {archive.name}\n", encoding="ascii")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("sdk", "build", "stage"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("--revision", required=True, help="Full Git revision embedded in the Release runner")
    p.add_argument("--dumpbin", default="dumpbin.exe")
    p.add_argument("--archive", type=Path, help="Also create a deterministic ZIP and SHA-256 sidecar")
    args = p.parse_args()
    root = Path(__file__).resolve().parents[1]
    sdk, build, stage = (v.resolve() for v in (args.sdk, args.build, args.stage))
    revision = args.revision.lower()
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("Expected a full source revision")
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    if "CMAKE_BUILD_TYPE:STRING=Release" not in cache or "WB_DESKTOP:BOOL=ON" not in cache:
        raise ValueError("Use the single-configuration desktop Release build")
    commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    runner = [row for row in commands if Path(row["file"]).as_posix().endswith("apps/runner/main.cpp")]
    if len(runner) != 1 or revision not in runner[0]["command"]:
        raise ValueError("Requested revision differs from the runner compilation manifest")
    if stage.exists():
        raise FileExistsError(f"Use a new stage directory: {stage}")
    lock = root / "cmake/locks/win-64.explicit.txt"
    stage.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=stage.parent) as scratch:
        source = Path(scratch) / "workbench"
        binary = source / "bin"
        runtime, windows, providers = copy_runtime(build, sdk, binary, args.dumpbin, lock)
        (binary / "qt.conf").write_bytes(b"[Paths]\nPrefix=.\nPlugins=.\n")
        (source / "cases").mkdir()
        for name in ("reference_cases.json", "comparison_study.json"):
            shutil.copyfile(root / "cases" / name, source / "cases" / name)
        deps = collect(providers, sdk, source / "notices")
        for name, details in compiled_inputs(cache, build, sdk).items():
            deps[name].update(details)
        write_json(source / "dependencies.json", deps)
        write_json(source / "runtime.json", {"binaries": runtime, "windows_imports": windows})
        shutil.copyfile(lock, source / "native-sdk.lock")
        shutil.copyfile(Path(__file__).with_name("THIRD-PARTY.txt"), source / "THIRD-PARTY.txt")
        files = {f.relative_to(source).as_posix(): sha256(f)
                 for f in sorted(source.rglob("*")) if f.is_file()}
        write_json(source / "manifest.json", {"format": 1, "platform": "Windows x64",
                   "configuration": "Release", "revision": revision, "files": files})
        source.rename(stage)
    print(f"Staged {len(files)} manifest members and {len(runtime)} PE files for {revision}.", flush=True)
    if args.archive:
        create_archive(stage, args.archive.resolve())
        print(f"Archive SHA-256 {sha256(args.archive)}")


if __name__ == "__main__":
    main()
