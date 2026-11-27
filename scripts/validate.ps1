[CmdletBinding()]
param([Parameter(Mandatory)][string]$EditorPath, [switch]$Performance, [switch]$Record, [switch]$Geometry,
      [switch]$SaveAs, [switch]$Markdown, [switch]$TrayThemeLinks, [switch]$TabLabels)

$ErrorActionPreference = 'Stop'
$editor = (Resolve-Path -LiteralPath $EditorPath).ProviderPath
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root 'build\windows-x64\Release'
$dir = Join-Path $root ('build\validation\' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + $PID)
New-Item -ItemType Directory -Path $dir | Out-Null
$testArgs = @((Join-Path $bin 'Notepad4Sidebar.exe'), $editor, (Join-Path $bin 'WindowTestHost.exe'), $dir)
if ($Performance) { $testArgs += '--performance' }
if ($Record) { $testArgs += '--record' }
if ($Geometry) { $testArgs += '--geometry' }
if ($SaveAs) { $testArgs += '--save-as' }
if ($Markdown) { $testArgs += '--markdown' }
if ($TrayThemeLinks) { $testArgs += '--tray-theme-links' }
if ($TabLabels) { $testArgs += '--tab-labels' }
Write-Output "Evidence: $dir"
& (Join-Path $bin 'notepad_tests.exe') @testArgs | Tee-Object -FilePath (Join-Path $dir 'results.txt')
exit $LASTEXITCODE
