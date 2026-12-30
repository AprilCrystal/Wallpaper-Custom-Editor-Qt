# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Run locally from an unpacked, trusted Windows x64 release. Needs no build tree.
[CmdletBinding()]
param(
    [string]$Release,
    [string]$Work = [IO.Path]::GetTempPath()
)
$ErrorActionPreference = 'Stop'
if (-not [Environment]::Is64BitProcess) {throw 'Use 64-bit Windows PowerShell or PowerShell 7.'}
# Windows PowerShell 5.1 sets PSScriptRoot after evaluating default parameters.
if (-not $Release) { $Release = $PSScriptRoot }
$base = (Get-Item -LiteralPath $Release).FullName
$workDir = Join-Path (Get-Item -LiteralPath $Work).FullName ('wpe-check-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $workDir
$system = [Environment]::GetFolderPath('Windows')
$flags = [StringComparison]::OrdinalIgnoreCase
if (-not ('WpeVerification.Native' -as [type])) {
    Add-Type -Namespace WpeVerification -Name Native -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint value);
[DllImport("kernel32.dll")] public static extern uint GetErrorMode();
'@
}

function New-WpeProbeProcess([string]$Name, [string]$Arguments) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = Join-Path $base $Name
    $info.Arguments = $Arguments
    $info.WorkingDirectory = $workDir
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.RedirectStandardInput = $true
    $info.EnvironmentVariables['PATH'] = "$system\System32;$system"
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -match '^(QT_|WPE_TEST_|QML)') { $info.EnvironmentVariables.Remove($key) }
    }
    return [Diagnostics.Process]::Start($info)
}

function Invoke-WpeProbeCommand([string]$Name, [string]$Arguments, [string]$Data = '') {
    $child = New-WpeProbeProcess $Name $Arguments
    try {
        $out = $child.StandardOutput.ReadToEndAsync()
        $err = $child.StandardError.ReadToEndAsync()
        if ($Data.Length) { $child.StandardInput.WriteLine($Data) }
        $child.StandardInput.Close()
        if (-not $child.WaitForExit(30000)) {throw "$Name timeout"}
        if ($Name -eq 'wpe-capture.exe') {
            if ($child.ExitCode -eq 0 -or $err.Result -notmatch 'Usage:') { throw 'Capture helper startup failed' }
        } elseif ($child.ExitCode -ne 0) {
            throw "$Name failed ($($child.ExitCode)) $($err.Result)"
        }
        return $out.Result
    } finally {
        if (-not $child.HasExited) { $child.Kill(); $child.WaitForExit() }
        $child.Dispose()
    }
}

$original = [WpeVerification.Native]::GetErrorMode()
try {
    $null = [WpeVerification.Native]::SetErrorMode($original -bor 0x8003)
    $calls = @'
[{"name":"scene_new","arguments":{"title":"Portable","width":640,"height":360,"background":"#273447"}},
 {"name":"solid_create","arguments":{"name":"Square","color":"#DBAB45","width":60,"height":60}},
 {"name":"scene_save","arguments":{"output":"check.pkg"}},
 {"name":"scene_open","arguments":{"input":"check.pkg"}},
 {"name":"scene_tree","arguments":{}}]
'@
    $report = Invoke-WpeProbeCommand 'wpe-tools.exe' 'run -' $calls
    if ($report -notmatch 'Square') {throw 'The edited scene did not reopen'}
    $package = Invoke-WpeProbeCommand 'wpe-pkg.exe' 'list check.pkg'
    if ($package -notmatch 'scene\.json') {throw 'Missing scene.json'}
    $null = Invoke-WpeProbeCommand 'wpe-capture.exe' ''
    $null = Invoke-WpeProbeCommand 'ffmpeg.exe' '-version'
    # Only inspect the child we created. Its window uses Qt's offscreen plugin.
    $app = New-WpeProbeProcess 'WPE.exe' '-platform offscreen --state-dir . check.pkg'
    try {
        $null = $app.StandardError.ReadToEndAsync()
        $null = $app.StandardOutput.ReadToEndAsync()
        $app.StandardInput.Close()
        if ($app.WaitForExit(3000)) { throw "WPE.exe exited during startup ($($app.ExitCode))" }
        $local = @()
        $extra = @()
        foreach ($module in $app.Modules) {
            if ($module.FileName.StartsWith($base + '\', $flags)) {
                $local += $module.ModuleName
            } elseif (-not $module.FileName.StartsWith($system + '\', $flags)) {
                $extra += $module.ModuleName
            }
        }
        foreach ($needed in @('WPE.exe','Qt6Core.dll','Qt6Gui.dll','Qt6Widgets.dll','qoffscreen.dll','liblz4.dll')) {
            if ($local -notcontains $needed) {throw "Expected $needed inside the release"}
        }
        if ($extra.Count) {throw ('Review non-system modules outside the release: ' + ($extra -join ', '))}
        Write-Output "Portable startup OK. $($local.Count) local modules. No external non-system modules."
    } finally {
        if (-not $app.HasExited) { $app.Kill(); $app.WaitForExit() }
        $app.Dispose()
    }
    Write-Output "Five programs started, scene created and reopened. Test files: $workDir"
} finally {
    $null = [WpeVerification.Native]::SetErrorMode($original)
}
