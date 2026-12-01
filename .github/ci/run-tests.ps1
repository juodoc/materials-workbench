param(
    [Parameter(Mandatory)][ValidateSet('desktop', 'headless')][string]$Preset,
    [switch]$ExerciseFailure
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
Set-Location -LiteralPath $root
$logs = (New-Item -Force -ItemType Directory "out/ci/$Preset").FullName
$product = Join-Path $root "out/build/$Preset"
$probes = Join-Path $root "out/ci-build/$Preset"

function Run-Suite([string]$Name, [string]$BuildDir, [switch]$RequireTests) {
    $inventory = ctest --test-dir $BuildDir --show-only=json-v1
    $inventory | Set-Content "$logs/$Name-inventory.json"
    $tests = ($inventory -join "`n" | ConvertFrom-Json).tests
    if ($tests.Count -eq 0) {
        if ($RequireTests) { throw "$Name has no registered tests." }
        "No product tests registered in this revision." | Tee-Object "$logs/$Name-status.txt"
        return
    }
    $junit = "$logs/$Name-junit.xml"
    $output = "$logs/$Name-ctest.log"
    try {
        ctest --test-dir $BuildDir --no-tests=error --verbose --output-junit $junit --output-log $output
    } finally {
        if (Test-Path $junit) {
            [xml]$report = Get-Content -LiteralPath $junit -Raw
            $summary = foreach ($case in $report.SelectNodes('//testcase')) {
                $status = if ($case.SelectSingleNode('skipped')) { 'SKIPPED' }
                          elseif ($case.SelectSingleNode('failure')) { 'FAILED' }
                          elseif ($case.SelectSingleNode('error')) { 'ERROR' }
                          else { 'PASSED' }
                "$status $($case.name)"
            }
            $summary | Tee-Object "$logs/$Name-status.txt"
            if ($env:GITHUB_STEP_SUMMARY) {
                @("### $Preset $Name", '', '```text') + @($summary) + '```' |
                    Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY
            }
            if ($Name -eq 'dependencies' -and
                !$report.SelectSingleNode("//testcase[@name='ci_external_skip_control']/skipped")) {
                throw 'The optional-data control did not produce a JUnit skipped node.'
            }
        }
    }
}

$fingerprint = @(
    "preset=$Preset", "commit=$(git rev-parse HEAD)", "runner=$env:RUNNER_OS",
    "image=$env:ImageOS $env:ImageVersion", "mfem_commit=$env:MFEM_REV",
    "native_lock_sha256=$((Get-FileHash cmake/locks/win-64.explicit.txt).Hash)",
    "cmake=$(cmake --version | Select-Object -First 1)", "ninja=$(ninja --version)"
)
$fingerprint | Set-Content "$logs/fingerprint.txt"
cmake --preset $Preset
Get-ChildItem "$product/CMakeFiles" -Recurse -Filter 'CMakeCXXCompiler.cmake' |
    ForEach-Object { Select-String -Path $_.FullName -Pattern '^set\(CMAKE_CXX_COMPILER(_ID|_VERSION)? "' } |
    ForEach-Object { $_.Line } | Add-Content "$logs/fingerprint.txt"
Get-Content "$product/CMakeCache.txt" | Select-String '^(MFEM_DIR|Qt6_DIR|VTK_DIR|SQLite3_LIBRARY):' |
    ForEach-Object { $_.Line } | Add-Content "$logs/fingerprint.txt"
cmake --build --preset $Preset --parallel 2
Run-Suite -Name product -BuildDir $product

$desktop = if ($Preset -eq 'desktop') { 'ON' } else { 'OFF' }
$oracle = if ($ExerciseFailure) { 12 } else { 11 }
cmake -S .github/ci/probes -B $probes -G Ninja '-DCMAKE_BUILD_TYPE=Release' "-DWB_DESKTOP=$desktop" "-DWB_CI_EXPECTED_DOT=$oracle"
cmake --build $probes --parallel 2
Run-Suite -Name dependencies -BuildDir $probes -RequireTests
