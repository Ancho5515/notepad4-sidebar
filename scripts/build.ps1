[CmdletBinding()]
param([ValidateSet('Debug', 'Release')][string]$Configuration = 'Release')

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'cmake-tools.ps1')
$tools = Get-CMakeTools
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    & $tools.CMake --version
    & $tools.CMake --preset windows-x64
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $tools.CMake --build --preset $Configuration.ToLowerInvariant() -- /m:1 /nodeReuse:false
    exit $LASTEXITCODE
} finally { Pop-Location }
