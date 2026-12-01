# Portable Windows release

Build both programs in one x64 desktop Release tree. Keep the explicit Windows SDK's micromamba package cache alongside the SDK so the stager can recover the dependency authors' notices and Qt's complete corresponding build recipe. Use Python 3.11 or later, the Visual Studio x64 Developer PowerShell and the [pinned SDK lock](../cmake/locks/win-64.explicit.txt). Both the stage and archive need new destination paths.

~~~powershell
$revision = (git rev-parse HEAD).Trim()
cmake --preset desktop "-DWB_BUILD_FINGERPRINT=$revision" -DWB_REQUIRE_COMPLETE=ON
cmake --build --preset desktop --parallel 4
python packaging/stage.py --sdk $sdk --build out/build/desktop --stage out/release/staged --revision $revision --archive out/release/workbench-win64.zip
~~~

The ZIP opens at its root. Extract it to a writable installation folder and start `bin/workbench.exe`. The paired optical study is reproducible from the installed command-line entry.

~~~powershell
bin/workbench_runner.exe run study.wbstudy cases/comparison_study.json
bin/workbench_runner.exe replay study.wbstudy optical-pair-v1 changed-band
bin/workbench.exe --study study.wbstudy --report optical-pair-v1 --observation changed-band
~~~

To repeat the installation check, compare the archive digest with its adjacent `.sha256`, extract it into a new directory and supply a new output directory for measurements. The harness uses the native Windows Qt plugin. It checks every installed file, runs both MFEM references, saves and reopens an actual paired study, inspects the native window's loaded module paths, then closes it normally. A fresh hosted Windows job runs the same verifier from the downloaded artifact. Its retained evidence includes the archive digest, measured reaction forces, plot/sample records and module inventory.

~~~powershell
$archive = 'out/release/workbench-win64.zip'
$expected = ((Get-Content "$archive.sha256" -Raw) -split '\s+')[0]
if ((Get-FileHash $archive).Hash -ne $expected) { throw 'Archive digest mismatch' }
Expand-Archive $archive 'out/release/Installed Workbench'
python packaging/verify.py --stage 'out/release/Installed Workbench' --results out/release/evidence --revision $revision
~~~

The archive manifest records SHA-256 for every shipped member. The PE dependency inventory identifies the provider of each runtime file. Each redistributed conda package is matched to the SDK lock, with upstream authors' notices, versions and package hashes preserved. MFEM and nlohmann/json are identified by pinned upstream Git object and license digest. Archive member order, permissions and timestamps are fixed so the same built files reproduce the same ZIP. The artifact includes the two executables and the two reference-case manifests. Measurements against the external datasets are recorded separately in the [scientific qualification](../planning/evidence/Q04.md).
