"""Collect PE imports and their providers from the locked native SDK."""
from collections import deque
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_sdk(sdk, lock):
    pinned = dict(row.rsplit("#", 1) for row in lock.read_text().splitlines()
                  if row.startswith("https://"))
    records, owners = {}, {}
    for path in sorted((sdk / "conda-meta").glob("*.json")):
        data = json.loads(path.read_text(encoding="utf-8"))
        records[data["name"]] = data
        for member in data.get("paths_data", {}).get("paths", []):
            name = member["_path"].replace("\\", "/").lower()
            owners[name] = (data["name"], member.get("sha256_in_prefix") or member.get("sha256"))
    return records, owners, pinned


def copy_runtime(build, sdk, binary, dumpbin, lock):
    records, owners, pinned = read_sdk(sdk, lock)
    pending = deque([
        ("workbench.exe", build / "apps/workbench/workbench.exe"),
        ("workbench_runner.exe", build / "apps/runner/workbench_runner.exe"),
        ("platforms/qwindows.dll", sdk / "Library/lib/qt6/plugins/platforms/qwindows.dll"),
    ])
    system = Path(os.environ["SystemRoot"]) / "System32"
    imports, copied = set(), {}
    while pending:
        relative, source = pending.popleft()
        key = relative.lower()
        if key in copied:
            continue
        target = binary / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        source_digest = sha256(source)
        if source.is_relative_to(sdk):
            provider, expected = owners[source.relative_to(sdk).as_posix().lower()]
            data = records[provider]
            if data.get("sha256") != pinned.get(data["url"]) or not data.get("sha256"):
                raise ValueError(f"{provider} differs from the locked SDK")
            if source_digest != expected:
                raise ValueError(f"Installed {source.name} differs from its package metadata")
        else:
            provider = "Materials Workbench"
        shutil.copyfile(source, target)
        if sha256(target) != source_digest:
            raise ValueError(f"File changed while copying {source.name}")
        copied[key] = {"provider": provider, "sha256": source_digest}
        listing = subprocess.run([dumpbin, "/nologo", "/dependents", source],
                                 check=True, capture_output=True, text=True).stdout
        names = re.findall(r"^\s+([^\s]+\.dll)\s*$", listing, re.MULTILINE | re.IGNORECASE)
        for name in names:
            lower = name.lower()
            if lower.startswith(("api-ms-win-", "ext-ms-win-")):
                imports.add(lower)
                continue
            dll = next((p / name for p in (sdk / "Library/bin", sdk) if (p / name).is_file()), None)
            if dll:
                pending.append((name, dll))
            elif (system / name).is_file():
                imports.add(lower)
            else:
                raise FileNotFoundError(f"{source.name} imports unresolved {name}")
    providers = {v["provider"] for v in copied.values()} - {"Materials Workbench"}
    return copied, sorted(imports), {p: records[p] for p in sorted(providers)}
