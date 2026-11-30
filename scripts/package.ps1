$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
$exe = Join-Path $root 'build\windows-x64\Release\Notepad4Sidebar.exe'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'Build Release before packaging.' }
$report = Join-Path $root 'docs\VALIDATION.md'
if (-not (Test-Path -LiteralPath $report -PathType Leaf)) { throw 'The validation report is required.' }
New-Item -ItemType Directory -Path $dist -Force | Out-Null
$outExe = Join-Path $dist 'Notepad4Sidebar.exe'
Copy-Item -LiteralPath $exe -Destination $outExe -Force
$files = @($outExe, (Join-Path $root 'README.md'), (Join-Path $root 'NOTICE.txt'), (Join-Path $root 'docs'),
          (Join-Path $root 'third_party\md4c\LICENSE.md'), (Join-Path $root 'third_party\tinta\LICENSE.txt'))
$zip = Join-Path $dist 'Notepad4Sidebar-win-x64.zip'
Compress-Archive -LiteralPath $files -DestinationPath $zip -Force
Get-FileHash -LiteralPath $outExe, $zip -Algorithm SHA256
