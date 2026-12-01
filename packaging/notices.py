"""Preserve the upstream authors' notices and source identities for the distributed code."""
import hashlib
from pathlib import Path
import re
import shutil
import subprocess


# These upstream files are shipped with the packager. Hashes are of upstream LF text.
UPSTREAM = {
    "mfem": ("MFEM-LICENSE", "https://raw.githubusercontent.com/mfem/mfem/d964264cdb9a13e94a201b6c236c7721e0c8765f/LICENSE",
             "e02fd5c34566e96888009d27c4ea0e70fe8cf72f9793fdc1d9272f20f1f05b64"),
    "nlohmann_json": ("JSON-LICENSE.MIT", "https://raw.githubusercontent.com/nlohmann/json/55f93686c01528224f448c19128836e7df245f72/LICENSE.MIT",
                      "46a65cffd1ea955132d95a8dd921640714a8d6b537d2e4e482d31145ae95b603"),
    "libfreetype6": ("FTL.TXT", "https://raw.githubusercontent.com/freetype/freetype/0a0221a1347e2f1e07c395263540026e9a0aa7c7/docs/FTL.TXT",
                     "5a5ee54c5001bbad1cdc1a57cc3dd4c42199b2da09d39c7ee41fab002d02967f"),
    "qt6-main": ("GPL-3.0-only.txt", "https://raw.githubusercontent.com/qt/qtbase/000d6c62f7880bb8d3054724e8da0b8ae244130e/LICENSES/GPL-3.0-only.txt",
                 "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903"),
}
COMPILED = {
    "mfem": {"version": "4.10.0", "linkage": "static",
             "source": "https://github.com/mfem/mfem", "revision": "d964264cdb9a13e94a201b6c236c7721e0c8765f"},
    "nlohmann_json": {"version": "3.12.0", "linkage": "header-only",
                      "source": "https://github.com/nlohmann/json", "revision": "55f93686c01528224f448c19128836e7df245f72"},
}

def compiled_inputs(cache, build, sdk):
    """Identify the static library and header tree selected by this CMake build."""
    def config_dir(key):
        match = re.search(rf"^{key}:PATH=(.+)$", cache, re.MULTILINE)
        return Path(match.group(1)) if match else Path()

    mfem = config_dir("MFEM_DIR")
    version = (mfem / "MFEMConfigVersion.cmake").read_text()
    flags = (mfem / "MFEMConfig.cmake").read_text()
    targets = (mfem / "MFEMTargets.cmake").read_text()
    if ('set(PACKAGE_VERSION "4.10.0")' not in version or "set(MFEM_USE_DOUBLE ON)" not in flags
            or "set(MFEM_USE_MPI OFF)" not in flags or "add_library(mfem STATIC IMPORTED)" not in targets):
        raise ValueError("The release requires the pinned serial, binary64 static MFEM configuration")
    location = re.search(r'IMPORTED_LOCATION_RELEASE "\$\{_IMPORT_PREFIX\}/([^"]+)"',
                         (mfem / "MFEMTargets-release.cmake").read_text())
    if not location:
        raise ValueError("Missing compiled MFEM archive in its release target configuration")
    library = mfem.parents[2] / location.group(1)
    with library.open("rb") as f:
        lib_digest = hashlib.file_digest(f, "sha256").hexdigest()
    json_config = config_dir("nlohmann_json_DIR")
    if json_config.is_dir() and (json_config / "nlohmann_jsonConfigVersion.cmake").is_file():
        version = (json_config / "nlohmann_jsonConfigVersion.cmake").read_text()
        if 'set(PACKAGE_VERSION "3.12.0")' not in version:
            raise ValueError("The release requires nlohmann/json 3.12.0")
        include = next(parent / "include/nlohmann" for parent in json_config.parents
                       if (parent / "include/nlohmann/json.hpp").is_file())
    else:
        checkout = build / "_deps/nlohmann_json-src"
        revision = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"], text=True).strip()
        if revision != COMPILED["nlohmann_json"]["revision"]:
            raise ValueError("Unexpected fetched header-only source revision")
        include = checkout / "include/nlohmann"
    tree = hashlib.sha256()
    for header in sorted(include.rglob("*.hpp")):
        tree.update(header.relative_to(include).as_posix().encode() + b"\0")
        tree.update(hashlib.sha256(header.read_bytes()).digest())
    return {"mfem": {"static_library_sha256": lib_digest, "precision": "binary64", "parallel": False},
            "nlohmann_json": {"header_tree_sha256": tree.hexdigest(),
                              "supplied_by_locked_sdk": include.is_relative_to(sdk)}}


def collect(records, sdk, root):
    result = {k: dict(v) for k, v in COMPILED.items()}
    for provider, data in records.items():
        destination = root / provider
        destination.mkdir(parents=True)
        distribution = Path(data["extracted_package_dir"])
        licenses = distribution / "info/licenses"
        if licenses.is_dir():
            shutil.copytree(licenses, destination, dirs_exist_ok=True)
        if provider == "libsqlite":
            header = (sdk / "Library/include/sqlite3.h").read_text(encoding="utf-8")
            (destination / "upstream-dedication.txt").write_text(
                header.split("*****", 1)[0] + "*/\nhttps://sqlite.org/copyright.html\n", encoding="utf-8")
        if provider == "qt6-main":
            shutil.copytree(distribution / "info/recipe", destination / "corresponding-build-recipe")
        if provider == "vtk-base":
            shutil.copytree(sdk / "Library/share/licenses/VTK", destination / "upstream-module-notices")
        result[provider] = {"version": data["version"], "build": data["build"], "license": data["license"],
                            "package_url": data["url"], "package_sha256": data["sha256"]}
    source = Path(__file__).with_name("notices")
    for provider, (name, url, digest) in UPSTREAM.items():
        raw = (source / name).read_bytes().replace(b"\r\n", b"\n")
        if hashlib.sha256(raw).hexdigest() != digest:
            raise ValueError(f"Upstream notice text differs for {provider}")
        (root / provider).mkdir(parents=True, exist_ok=True)
        (root / provider / name).write_bytes(raw)
        result[provider]["upstream_notice"] = {"url": url, "sha256": digest}
    for provider, data in result.items():
        files = sorted(p.relative_to(root / provider).as_posix()
                       for p in (root / provider).rglob("*") if p.is_file())
        if not files:
            raise ValueError(f"Missing upstream notice for {provider}")
        data["notice_files"] = files
    return result
