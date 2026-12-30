# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Serial opt-in tests for generated, silent fixtures. Never start the user's
# desktop player here. Every probe must use the checked, existing player PID.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Player,
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][ValidateSet('fonts','surfaces','picking','camera','cameraMotion','cameraQueue','pathsFixed','pathsMotion','pathsQueue','pathsLoop','projection','pickingBaseline','pickingTransform')][string]$Suite,
    [string]$Report,
    [string]$Source,
    [string]$Python = 'python.exe',
    [switch]$CheckOnly
)
$ErrorActionPreference = 'Stop'
$playerFile = Get-Item -LiteralPath $Player
$cli = Get-Item -LiteralPath $Exe
if ($playerFile.Name -notin @('wallpaper64.exe','wallpaper32.exe') -or $cli.Name -ne 'wpe-tools.exe') {
    throw 'Specify the selected Wallpaper Engine player and the deployed WPE command line executable.'
}
$assets = Join-Path $playerFile.DirectoryName 'assets'
if (-not (Test-Path -LiteralPath $assets -PathType Container)) { throw 'No asset library next to player' }
$runtime = Get-Command -Name $Python -CommandType Application -ErrorAction Stop | Select-Object -First 1
$probe = switch ($Suite) {
    'fonts' { 'verify_font_alignment.py' }
    'surfaces' { 'verify_blend_surfaces.py' }
    'picking' { 'verify_picking.py' }
    'pickingBaseline' { 'verify_picking.py' }
    'pickingTransform' { 'verify_picking.py' }
    'camera' { 'verify_camera_paths.py' }
    'cameraMotion' { 'verify_camera_paths.py' }
    'cameraQueue' { 'verify_camera_paths.py' }
    'pathsFixed' { 'verify_camera_paths.py' }
    'pathsMotion' { 'verify_camera_paths.py' }
    'pathsQueue' { 'verify_camera_paths.py' }
    'pathsLoop' { 'verify_camera_paths.py' }
    'projection' { 'verify_projection.py' }
}
if (-not $CheckOnly) {
    if (-not $Report -or [IO.Path]::GetExtension($Report) -ne '.json' -or (Test-Path -LiteralPath $Report)) {
        throw 'Choose a fresh JSON report in the local build directory.'
    }
    $folder = Get-Item -LiteralPath (Split-Path -Parent $Report)
    $build = (Get-Item -LiteralPath (Join-Path $PSScriptRoot '../build')).FullName
    $parent = $folder
    while ($parent -and $parent.FullName -ne $build) {
        if ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Linked report directory' }
        $parent = $parent.Parent
    }
    if (-not $parent -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Use a separate, unlinked build directory.'
    }
    $Report = Join-Path $folder.FullName (Split-Path -Leaf $Report)
}

if (-not ('WpeProbe.Windows' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
namespace WpeProbe {
    public static class Windows {
        private delegate bool Visit(IntPtr window, IntPtr unused);
        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool EnumWindows(Visit callback, IntPtr unused);
        [DllImport("user32.dll", CharSet=CharSet.Unicode)]
        private static extern int GetWindowText(IntPtr window, StringBuilder text, int length);
        [DllImport("user32.dll")]
        private static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
        public static bool HasPreview(uint player) {
            bool found = false;
            if (!EnumWindows(delegate(IntPtr hwnd, IntPtr unused) {
                uint owner;
                GetWindowThreadProcessId(hwnd, out owner);
                if (owner == player) {
                    var title = new StringBuilder(128);
                    if (GetWindowText(hwnd, title, title.Capacity) > 0 &&
                        title.ToString().StartsWith("WPE-Preview-", StringComparison.Ordinal)) found = true;
                }
                return true;
            }, IntPtr.Zero)) throw new System.ComponentModel.Win32Exception();
            return found;
        }
    }
}
'@
}
function Assert-WpePlayerIdle([int]$Expected) {
    $running = @(Get-Process -Name $playerFile.BaseName -ErrorAction Stop)
    if ($running.Count -ne 1 -or $running[0].Path -ne $playerFile.FullName -or
        -not $running[0].Responding -or ($Expected -and $Expected -ne $running[0].Id)) {
        throw 'Selected player is unavailable or changed. No retries.'
    }
    $blockers = @('wpe-capture','tst_viewer','native-zoom-test','direct-input-test','pointer-test',
                  'wpe-tools','verify-header','verify-initial')
    if (Get-Process -Name $blockers -ErrorAction SilentlyContinue) { throw 'Another WPE tool is active.' }
    # A test may be between native windows, with no capture process yet.
    $py = Get-CimInstance -ClassName Win32_Process -Filter "Name LIKE 'python%.exe' OR Name = 'py.exe'"
    foreach ($job in $py) {
        if (-not $job.CommandLine -or $job.CommandLine -match '(?i)--player\b|\bverify_native_|\bnative[-_]test') {
            throw 'Cannot rule out a competing native test.'
        }
    }
    if ([WpeProbe.Windows]::HasPreview($running[0].Id)) { throw 'An existing named preview is active.' }
    return $running[0].Id
}

$lock = [Threading.Mutex]::new($false,'Local\WPE-Serial-Preview-Tests')
$owned = $false
$oldUnattended = $env:WPE_TEST_UNATTENDED
try {
    try { $owned = $lock.WaitOne(0) }
    catch [Threading.AbandonedMutexException] {
        $owned = $true
        throw 'Previous test exited unexpectedly. Inspect the player before trying again.'
    }
    if (-not $owned) { throw 'Another serial test is already in progress.' }
    $playerId = Assert-WpePlayerIdle 0
    if ($CheckOnly) {
        Write-Output 'Idle. No preview started.'
    } else {
        $env:WPE_TEST_UNATTENDED = '1'
        $path = Join-Path $PSScriptRoot $probe
        $options = @()
        if ($Suite -eq 'projection') {
            if (-not $Source -or -not (Test-Path -LiteralPath $Source -PathType Container)) {
                throw 'Specify the read-only sample folder for the audited script.'
            }
            $options = @('--source',(Get-Item -LiteralPath $Source).FullName)
        }
        if ($Suite -eq 'pickingBaseline') { $options = @('--matrix','--observe') }
        if ($Suite -eq 'pickingTransform') { $options = @('--matrix') }
        if ($Suite -eq 'cameraMotion') { $options = @('--scenario','motion') }
        if ($Suite -eq 'cameraQueue') { $options = @('--scenario','queue') }
        if ($Suite -eq 'pathsFixed') { $options = @('--author') }
        if ($Suite -eq 'pathsMotion') { $options = @('--author','--scenario','motion','--mcp') }
        if ($Suite -eq 'pathsQueue') { $options = @('--author','--scenario','queue') }
        if ($Suite -eq 'pathsLoop') { $options = @('--author','--scenario','loop','--mcp') }
        & $runtime.Source -B $path --exe $cli.FullName --player $playerFile.FullName --assets $assets --report $Report @options
        if ($LASTEXITCODE -ne 0) { throw "Native test failed ($LASTEXITCODE). No retries." }
        $null = Assert-WpePlayerIdle $playerId
        Write-Output 'Test finished. Same player and no remaining preview.'
    }
} finally {
    $env:WPE_TEST_UNATTENDED = $oldUnattended
    if ($owned) { $lock.ReleaseMutex() }
    $lock.Dispose()
}
