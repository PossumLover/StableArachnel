# Runs the already built Windows test suites with full page heap on: every allocation gets its own
# pages, so touching freed memory or running off a block crashes at that instruction instead of
# corrupting the heap quietly. MinGW has no AddressSanitizer, and some memory bugs exist only in
# the MinGW build, so the Linux sanitizer job cannot replace this.
#
# Page heap is switched on per program name under HKLM, so this only runs on a CI machine.
param(
    [string]$AppBuild = "build-win",
    [string]$TestBuild = "build-network-tests"
)
$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $false
if ($env:GITHUB_ACTIONS -ne "true") { throw "Changes machine-wide debug settings: CI only" }

$options = "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options"

function Enable-PageHeap([string]$Exe) {
    $key = Join-Path $options (Split-Path $Exe -Leaf)
    New-Item -Path $key -Force | Out-Null
    New-ItemProperty -Path $key -Name GlobalFlag -PropertyType DWord -Value 0x02000000 -Force | Out-Null
    New-ItemProperty -Path $key -Name PageHeapFlags -PropertyType DWord -Value 0x3 -Force | Out-Null
}

# Page heap applies under gdb too, so a second run shows where the suite crashed.
function Show-Crash([string]$Exe) {
    Write-Host "::group::gdb $(Split-Path $Exe -Leaf)"
    & gdb -batch -ex "set pagination off" -ex run -ex bt -ex "thread apply all bt 12" $Exe 2>&1 |
        Where-Object { $_ -notmatch "^\[(New )?Thread" } | Select-Object -Last 200 | Out-Host
    Write-Host "::endgroup::"
}

$canary = Join-Path $AppBuild "memory_canary.exe"
& g++ -O0 -o $canary tests/memory_canary.cpp
if ($LASTEXITCODE -ne 0) { throw "Could not build the canary" }
Enable-PageHeap $canary
& $canary | Out-Host
if ($LASTEXITCODE -eq 0) { throw "Page heap is not active: a write to freed memory went unnoticed" }
Write-Host ("Page heap is active (canary stopped with 0x{0:X8})" -f $LASTEXITCODE)

$suites = @("torrent_shutdown_tests", "core_flow_tests" | ForEach-Object { Join-Path $AppBuild "$_.exe" })
$suites += Get-ChildItem $TestBuild -Filter "*_tests.exe" | ForEach-Object FullName
$failed = @()
foreach ($exe in $suites) {
    $name = Split-Path $exe -LeafBase
    Enable-PageHeap $exe
    $log = "page-heap-$name.txt"
    & $exe -o "$log,txt" | Out-Host
    $code = $LASTEXITCODE
    $totals = if (Test-Path $log) { Select-String -Path $log -Pattern "^Totals" | ForEach-Object Line }
    Write-Host ("{0}: exit 0x{1:X8} {2}" -f $name, $code, ($totals -join " "))
    if ($code -ne 0) {
        $failed += $name
        if (Test-Path $log) { Get-Content $log -Tail 40 | Out-Host }
        Show-Crash $exe
    }
}
if ($failed) { throw "Failed under page heap: $($failed -join ', ')" }
