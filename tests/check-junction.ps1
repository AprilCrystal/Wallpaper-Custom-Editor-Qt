# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Run in PowerShell 7+ against the Windows executable.
#requires -Version 7.0
param([string]$Executable = "$PSScriptRoot\..\build\release\wpe-pkg.exe")

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$exe = (Get-Item -LiteralPath $Executable).FullName
$base = Split-Path -LiteralPath $exe
$root = Join-Path $base ("junction-test-" + [Guid]::NewGuid().ToString('N'))
$files = Join-Path $root 'files'
$outside = Join-Path $root 'outside'
$link = Join-Path $files 'linked'
$manifest = Join-Path $root 'wpe-package.json'
$resource = Join-Path $outside 'scene.json'
$sample = Join-Path $root 'test.pkg'

function Assert-WpeRejectedLink([string[]]$Arguments) {
    $output = & $exe @Arguments 2>&1
    if ($LASTEXITCODE -ne 1 -or "$output" -notmatch 'linked') {
        throw "Expected linked-directory rejection. Received $LASTEXITCODE $output"
    }
}

$null = New-Item -ItemType Directory -Path $root
try {
    $null = New-Item -ItemType Directory -Path $files, $outside
    $null = New-Item -ItemType Junction -Path $link -Target $outside
    [IO.File]::WriteAllText($resource, '{}')
    [IO.File]::WriteAllText($manifest, '{"format":"wpe-pkg-1","version":"PKGV0024","entries":["linked/scene.json"]}')
    Assert-WpeRejectedLink -Arguments @('pack', $root, $sample)
    if (Test-Path -LiteralPath $sample) { throw 'Published a package through a junction' }

    [IO.File]::WriteAllText($manifest, '{"format":"wpe-pkg-1","version":"PKGV0024","entries":["local"]}')
    [IO.File]::WriteAllText((Join-Path $files 'local'), 'payload')
    & $exe pack $root $sample | Out-Null
    if ($LASTEXITCODE) { throw 'Failed to create control package' }
    Assert-WpeRejectedLink -Arguments @('unpack', $sample, (Join-Path $link 'unpacked'))
    Assert-WpeRejectedLink -Arguments @('extract', $sample, 'local', (Join-Path $link 'copy'))
    Assert-WpeRejectedLink -Arguments @('pack', $root, (Join-Path $link 'copy.pkg'))
    if ((Get-ChildItem -LiteralPath $outside -Force).Count -ne 1 -or [IO.File]::ReadAllText($resource) -ne '{}') {
        throw 'Changed outside directory'
    }
    Write-Output 'Junction checks passed for pack input, pack output, unpack and extract.'
} finally {
    # Only remove the junction itself. Never descend into a reparse point.
    if ((Get-Item -LiteralPath $link -ErrorAction SilentlyContinue).LinkType -eq 'Junction') {
        [IO.Directory]::Delete($link)
    }
    foreach ($file in @($resource, $manifest, $sample, (Join-Path $files 'local'))) {
        [IO.File]::Delete($file)
    }
    foreach ($dir in @($files, $outside, $root)) {
        if ([IO.Directory]::Exists($dir)) { [IO.Directory]::Delete($dir) }
    }
}
