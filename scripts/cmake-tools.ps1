function Get-CMakeTools {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $install = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
        if ($install) {
            $bin = Join-Path $install 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
            $cmake = Join-Path $bin 'cmake.exe'
            $ctest = Join-Path $bin 'ctest.exe'
            if ((Test-Path -LiteralPath $cmake) -and (Test-Path -LiteralPath $ctest)) {
                return @{ CMake = $cmake; CTest = $ctest }
            }
        }
    }
    return @{ CMake = (Get-Command cmake.exe -ErrorAction Stop).Source; CTest = (Get-Command ctest.exe -ErrorAction Stop).Source }
}
