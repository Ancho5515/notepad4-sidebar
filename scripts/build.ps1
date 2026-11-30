[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [switch]$CleanOldBuilds
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'cmake-tools.ps1')

function Remove-CompileOutput([IO.FileSystemInfo]$Item, [string]$BuildDirectory) {
    if ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return }
    $path = (Resolve-Path -LiteralPath $Item.FullName).ProviderPath
    if (-not $path.StartsWith($BuildDirectory + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Compile output is outside $BuildDirectory"
    }
    if ($Item.PSIsContainer) {
        $protected = Get-ChildItem -LiteralPath $path -Recurse -Force |
            Where-Object { ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -or ($_.PSIsContainer -and $_.Name -eq 'config') } |
            Select-Object -First 1
        if ($protected) {
            Write-Host "Keeping configuration or filesystem links in $path"
            return
        }
    }
    Remove-Item -LiteralPath $path -Recurse:$Item.PSIsContainer -Force
}

function Sync-LoginShortcut([string]$ShortcutPath, [string]$Root, [string]$Executable) {
    if (-not (Test-Path -LiteralPath $ShortcutPath -PathType Leaf)) { return }
    $file = Get-Item -LiteralPath $ShortcutPath -Force
    if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Expected a regular shortcut: $ShortcutPath" }

    $shell = New-Object -ComObject WScript.Shell
    $link = $shell.CreateShortcut($ShortcutPath)
    $previous = $link.TargetPath
    if (-not [IO.Path]::IsPathRooted($previous)) { return }
    $target = [IO.Path]::GetFullPath($previous)
    $comparison = [StringComparison]::OrdinalIgnoreCase
    if ([IO.Path]::GetFileName($target) -ne 'Notepad4Sidebar.exe' -or
        -not $target.StartsWith($Root + '\', $comparison)) { return }

    $directory = Split-Path -Parent $Executable
    if ($target -eq $Executable -and $link.WorkingDirectory -eq $directory) { return }
    if ($target -ne $Executable -and $link.Arguments -match '(?:^|\s)"?--portable"?(?=\s|$)') {
        $sourceSettings = Join-Path (Split-Path -Parent $target) 'config\settings.ini'
        $config = Join-Path $directory 'config'
        $settings = Join-Path $config 'settings.ini'
        if (Test-Path -LiteralPath $sourceSettings -PathType Leaf) {
            $existingConfig = Get-Item -LiteralPath $config -Force -ErrorAction SilentlyContinue
            if ($existingConfig -and (-not $existingConfig.PSIsContainer -or
                ($existingConfig.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
                throw "Expected a regular configuration directory: $config"
            }
            if (Test-Path -LiteralPath $settings -PathType Leaf) {
                if ((Get-FileHash -LiteralPath $sourceSettings).Hash -ne (Get-FileHash -LiteralPath $settings).Hash) {
                    throw "Both builds have different portable settings: $sourceSettings and $settings"
                }
            } else {
                [IO.Directory]::CreateDirectory($config) | Out-Null
                Copy-Item -LiteralPath $sourceSettings -Destination $settings
            }
        }
    }
    if ($link.IconLocation.StartsWith($previous + ',', $comparison)) {
        $link.IconLocation = $Executable + $link.IconLocation.Substring($previous.Length)
    }
    $link.TargetPath = $Executable
    $link.WorkingDirectory = $directory
    $link.Save()
    $saved = $shell.CreateShortcut($ShortcutPath)
    if ($saved.TargetPath -ne $Executable -or $saved.WorkingDirectory -ne $directory) {
        throw "Could not verify the updated login shortcut: $ShortcutPath"
    }
    Write-Host "Login startup: $Executable"
}

function Clear-PreviousCMakeOutputs([string]$CurrentBuild, [string]$BuildDirectory) {
    $release = Join-Path $CurrentBuild 'Release'
    $generatedFiles = @('CMakeCache.txt', 'CTestTestfile.cmake', 'cmake_install.cmake', 'DartConfiguration.tcl')
    $generatedDirs = @('CMakeFiles', 'Debug', 'RelWithDebInfo', 'MinSizeRel', 'x64')
    foreach ($item in Get-ChildItem -Force -LiteralPath $CurrentBuild) {
        if ($item.PSIsContainer) {
            if ($item.Name -in $generatedDirs -or $item.Name -like '*.dir') { Remove-CompileOutput $item $BuildDirectory }
        } elseif ($item.Name -in $generatedFiles -or $item.Extension -in @('.sln', '.vcxproj', '.filters')) {
            Remove-CompileOutput $item $BuildDirectory
        }
    }
    foreach ($item in Get-ChildItem -File -Force -LiteralPath $release) {
        if ($item.Name -ne 'Notepad4Sidebar.exe' -and $item.Extension -in @('.exe', '.lib', '.pdb', '.ilk', '.exp', '.obj')) {
            Remove-CompileOutput $item $BuildDirectory
        }
    }
}

function Clear-OldBuilds([string]$Root, [string]$BuildDirectory, [string]$CurrentBuild, [string]$TemporaryBuild) {
    $reparsePoint = [IO.FileAttributes]::ReparsePoint
    $buildPrefix = $BuildDirectory + '\'
    $pathComparison = [StringComparison]::OrdinalIgnoreCase
    $references = @(Get-Process -Name Notepad4Sidebar -ErrorAction SilentlyContinue | ForEach-Object { $_.Path })
    $shortcutFolders = @([Environment]::GetFolderPath('Startup'), (Join-Path $BuildDirectory 'launch'))
    $shortcuts = foreach ($folder in $shortcutFolders) {
        if ($folder -and (Test-Path -LiteralPath $folder -PathType Container)) {
            Get-ChildItem -File -Filter '*.lnk' -LiteralPath $folder | Where-Object { $_.Name -match 'Notepad4|Sidebar' }
        }
    }
    if ($shortcuts) {
        $shell = New-Object -ComObject WScript.Shell
        foreach ($shortcut in $shortcuts) {
            $link = $shell.CreateShortcut($shortcut.FullName)
            $references += @($link.TargetPath, $link.WorkingDirectory, $link.Arguments)
        }
    }
    $references = @($references | Where-Object { $_ } | ForEach-Object { $_.Replace('/', '\') })

    $pending = [Collections.Generic.Stack[string]]::new()
    $pending.Push($BuildDirectory)
    while ($pending.Count) {
        foreach ($directory in Get-ChildItem -Directory -Force -LiteralPath ($pending.Pop())) {
            if ($directory.FullName -in @($CurrentBuild, $TemporaryBuild) -or ($directory.Attributes -band $reparsePoint) -or
                $directory.Name -in @('validation', 'validation-input', 'launch', 'config')) { continue }

            $cache = Join-Path $directory.FullName 'CMakeCache.txt'
            if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) {
                $pending.Push($directory.FullName)
                continue
            }
            if (-not (Test-Path -LiteralPath (Join-Path $directory.FullName 'CMakeFiles') -PathType Container)) { continue }
            $path = (Resolve-Path -LiteralPath $directory.FullName).ProviderPath
            if (-not $path.StartsWith($buildPrefix, $pathComparison)) { throw "Build directory is outside $BuildDirectory" }

            $metadata = @{}
            foreach ($line in Get-Content -Encoding UTF8 -LiteralPath $cache) {
                if ($line -match '^CMAKE_(CACHEFILE_DIR|HOME_DIRECTORY):INTERNAL=(.+)$') {
                    $metadata[$Matches[1]] = $Matches[2].Replace('/', '\').TrimEnd('\')
                }
            }
            $source = $metadata['HOME_DIRECTORY']
            $prefix = $path + '\'
            if ($metadata['CACHEFILE_DIR'] -ne $path -or -not $source -or
                ($source -ne $Root -and -not $source.StartsWith($Root + '\', $pathComparison)) -or
                $source -eq $path -or $source.StartsWith($prefix, $pathComparison)) { continue }

            if ($references | Where-Object { $_ -eq $path -or $_.IndexOf($prefix, $pathComparison) -ge 0 } | Select-Object -First 1) {
                Write-Host "Keeping referenced build: $path"
                continue
            }
            try {
                Remove-CompileOutput $directory $BuildDirectory
                if (-not (Test-Path -LiteralPath $path)) { Write-Host "Removed old build: $path" }
            } catch {
                Write-Warning "Could not remove old build $path. $($_.Exception.Message)"
            }
        }
    }
}

$root = Split-Path -Parent $PSScriptRoot
$buildDirectory = Join-Path $root 'build'
$currentBuild = Join-Path $buildDirectory 'windows-x64'
$release = Join-Path $currentBuild 'Release'
$executable = Join-Path $release 'Notepad4Sidebar.exe'
$stage = $null
if ($CleanOldBuilds) {
    if ($Configuration -ne 'Release') { throw 'The one-click build produces Release only.' }
    foreach ($path in @($buildDirectory, $currentBuild, $release)) {
        $directory = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        if ($directory -and (-not $directory.PSIsContainer -or ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
            throw "Expected a regular build directory: $path"
        }
    }
    $stage = Join-Path $buildDirectory ('release-' + [IO.Path]::GetRandomFileName())
}
$tools = Get-CMakeTools
$buildLock = [Threading.Mutex]::new($false, 'Local\Notepad4Sidebar.Build')
$ownsBuildLock = $false
Push-Location -LiteralPath $root
try {
    try { $ownsBuildLock = $buildLock.WaitOne(0) }
    catch [Threading.AbandonedMutexException] { $ownsBuildLock = $true }
    if (-not $ownsBuildLock) { throw 'Another Notepad4 Sidebar build is running.' }

    & $tools.CMake --version
    if ($CleanOldBuilds) {
        & $tools.CMake --preset windows-x64 -B $stage -DBUILD_TESTING=OFF
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        & $tools.CMake --build $stage --config Release --target Notepad4Sidebar -- /m:1 /nodeReuse:false
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

        $compiled = Join-Path $stage 'Release\Notepad4Sidebar.exe'
        [IO.Directory]::CreateDirectory($release) | Out-Null
        $existing = Get-Item -LiteralPath $executable -Force -ErrorAction SilentlyContinue
        if ($existing) {
            if ($existing.PSIsContainer -or ($existing.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                throw "Expected a regular executable: $executable"
            }
            # Windows can retire the running image without keeping a named backup on disk.
            [IO.File]::Replace($compiled, $executable, [System.Management.Automation.Language.NullString]::Value)
        } else {
            [IO.File]::Move($compiled, $executable)
        }

        $startup = [Environment]::GetFolderPath('Startup')
        if ($startup) { Sync-LoginShortcut (Join-Path $startup 'Notepad4 Sidebar.lnk') $root $executable }
        Clear-PreviousCMakeOutputs $currentBuild $buildDirectory
        Clear-OldBuilds $root $buildDirectory $currentBuild $stage
        exit 0
    }

    & $tools.CMake --preset windows-x64
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $tools.CMake --build --preset $Configuration.ToLowerInvariant() -- /m:1 /nodeReuse:false
    exit $LASTEXITCODE
} finally {
    try {
        Pop-Location
        if ($stage -and (Test-Path -LiteralPath $stage -PathType Container)) {
            Remove-CompileOutput (Get-Item -LiteralPath $stage -Force) $buildDirectory
        }
    } finally {
        if ($ownsBuildLock) { $buildLock.ReleaseMutex() }
        $buildLock.Dispose()
    }
}
