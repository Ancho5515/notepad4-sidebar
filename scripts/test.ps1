[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [switch]$Interactive
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'cmake-tools.ps1')
$tools = Get-CMakeTools
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $argsForCTest = @('--preset', $Configuration.ToLowerInvariant(), '--no-tests=error')
    if (-not $Interactive) { $argsForCTest += @('-LE', 'interactive') }
    & $tools.CTest @argsForCTest
    exit $LASTEXITCODE
} finally { Pop-Location }
