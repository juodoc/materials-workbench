"""Validate the extracted Windows release using only bundled and Windows system paths."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

from windows_probe import inspect_window


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", required=True, type=Path)
    parser.add_argument("--results", required=True, type=Path)
    parser.add_argument("--revision", required=True)
    args = parser.parse_args()
    stage, results = args.stage.resolve(), args.results.resolve()
    require(not results.is_relative_to(stage), "Evidence belongs outside the package")
    results.mkdir(parents=True, exist_ok=False)
    manifest = json.loads((stage / "manifest.json").read_text(encoding="utf-8"))
    require(args.revision == manifest["revision"], "Archive source identity differs")
    actual = {p.relative_to(stage).as_posix(): digest(p) for p in stage.rglob("*")
              if p.is_file() and p != stage / "manifest.json"}
    require(actual == manifest["files"], "Package file inventory or content hash mismatch")
    binary, windows = stage / "bin", Path(os.environ["SystemRoot"]).resolve()
    # Redirect the application's user settings and studies into this new directory, including normal GUI launch.
    profile = results / "profile"
    profile.mkdir()
    env = {k: os.environ[k] for k in ("SystemRoot", "WINDIR", "SYSTEMDRIVE", "TEMP", "TMP",
                                       "PROGRAMDATA") if k in os.environ}
    env.update(PATH=os.pathsep.join(map(str, [binary, windows / "System32", windows])),
               QT_QPA_PLATFORM="windows", USERPROFILE=str(profile),
               APPDATA=str(profile / "Roaming"), LOCALAPPDATA=str(profile / "Local"))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    options = dict(cwd=results, env=env, startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW)
    cli, gui = binary / "workbench_runner.exe", binary / "workbench.exe"
    results_json = {"revision": manifest["revision"], "manifest_sha256": digest(stage / "manifest.json"),
                    "verified_files": len(actual), "path": env["PATH"], "commands": []}

    def capture(label, command, json_file=None):
        completed = subprocess.run(command, **options, capture_output=True, timeout=90)
        (results / (label + "-stderr.txt")).write_bytes(completed.stderr)
        (results / (label + "-stdout.txt")).write_bytes(completed.stdout)
        results_json["commands"].append({"label": label, "exit": completed.returncode})
        if completed.returncode:
            raise RuntimeError(f"{label} exited {completed.returncode}: {completed.stderr.decode(errors='replace')[-1000:]}")
        return json.loads(json_file.read_bytes() if json_file else completed.stdout)

    reference = capture("headless-elastic", [cli, "verify", stage / "cases/reference_cases.json",
                                               "affine-elastic-bar"])
    output = results / "desktop-elastic.json"
    desktop = capture("desktop-elastic", [gui, "--verify-elastic", output], output)
    force = reference["measurements"][0]
    require(reference["status"] == "verified" and desktop["passed"] and
            "MFEM v4.10" in force["backend"] and desktop["backend"] == force["backend"] and
            desktop["dofs"] == force["degrees_of_freedom"] and
            abs(force["right_reaction_N"] - 1) < 1e-7 and
            abs(force["right_reaction_N"] - desktop["right_reaction_N"]) < 1e-7 and
            abs(force["left_reaction_N"] - desktop["left_reaction_N"]) < 1e-7,
            "Installed MFEM reference disagrees between products")
    study = results / "paired.wbstudy"
    saved = capture("save-study", [cli, "run", study, stage / "cases/comparison_study.json"])
    reopened = capture("replay-study", [cli, "replay", study])
    require(saved["runs"] == reopened["runs"] and
            all(r["build_fingerprint"] == args.revision for r in saved["runs"]),
            "Separate processes changed run summaries or embedded build revision")
    report, observation = "optical-pair-v1", "changed-band"
    expected = capture("headless-observation", [cli, "replay", study, report, observation])["observation"]
    requested_view = [gui, "--study", study, "--report", report, "--observation", observation]
    output = results / "desktop-observation.json"
    observed = capture("desktop-observation", [*requested_view, "--export-observation", output], output)
    for quantity in ("left", "right", "plot"):
        require(observed[quantity] == expected[quantity], f"Installed desktop changed {quantity}")
    sample = observed["sample"]
    for field in ("id", "run_id", "step", "units", "time_s", "mean", "frame", "lower_m", "upper_m"):
        require(sample[field] == expected["sample"][field], f"Installed desktop changed sample {field}")
    volume = sample.get("support_m3", sample.get("occupied_volume_m3"))
    require(volume == expected["sample"]["support_m3"] and abs(volume - 1e-6) < 1e-15 and
            sample["mean"] == 1 and len(observed["plot"]["left"]) == 21,
            "Installed optical study lost known sample or plot evidence")
    modules = inspect_window(requested_view, options, binary, windows, results)
    results_json.update(mfem=desktop, sample_support_m3=volume, sample_mean=sample["mean"],
                        saved_steps=[r["accepted_snapshots"] for r in saved["runs"]],
                        plot_points=len(observed["plot"]["left"]), native_modules=modules)
    (results / "qualification.json").write_text(json.dumps(results_json, indent=2) + "\n", encoding="utf-8")
    print(f"{len(actual)} file hashes, two MFEM entries, paired study and native window passed. "
          f"{len(modules)} loaded modules confined to the package and Windows.")


if __name__ == "__main__":
    main()
