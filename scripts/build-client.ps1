param(
    [string]$QtRoot = "E:\Compile environment\msys64\mingw64",
    [string]$BuildDir = "client\qt\build-qt6"
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$qtRoot = (Resolve-Path -LiteralPath $QtRoot).Path
$buildPath = Join-Path $repoRoot $BuildDir
$env:Path = "$qtRoot\bin;$env:Path"

Push-Location $repoRoot
try {
    cmake -S client/qt -B $buildPath -G "MinGW Makefiles" `
        "-DCMAKE_CXX_COMPILER=$($qtRoot.Replace('\','/'))/bin/g++.exe" `
        "-DCMAKE_PREFIX_PATH=$($qtRoot.Replace('\','/'))"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    cmake --build $buildPath -j 4
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    $deployTool = Join-Path $qtRoot "bin\windeployqt6.exe"
    $executables = Get-ChildItem -LiteralPath $buildPath -Filter "*.exe" |
        Where-Object { $_.Name -eq "IM-Go.exe" -or $_.Name -like "goim_client*_tests.exe" }
    foreach ($executable in $executables) {
        & $deployTool --no-translations --no-system-d3d-compiler --no-opengl-sw $executable.FullName
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    # windeployqt 不复制 MinGW 运行时及 SQLite 动态库，显式部署以保证 ctest 可独立运行。
    $runtimeLibraries = @(
        "libgcc_s_seh-1.dll",
        "libstdc++-6.dll",
        "libwinpthread-1.dll",
        "libsqlite3-0.dll",
        "libiconv-2.dll",
        "libintl-8.dll",
        "libfreetype-6.dll",
        "libharfbuzz-0.dll",
        "libmd4c.dll",
        "libpng16-16.dll",
        "libbrotlicommon.dll",
        "libbrotlidec.dll",
        "libbz2-1.dll",
        "libglib-2.0-0.dll",
        "libgraphite2.dll",
        "libpcre2-8-0.dll"
    )
    foreach ($library in $runtimeLibraries) {
        $source = Join-Path $qtRoot "bin\$library"
        if (Test-Path -LiteralPath $source) {
            # 旧客户端仍在运行时，同版本的运行库可能正在使用，无需重复覆盖。
            $destination = Join-Path $buildPath $library
            if ((Test-Path -LiteralPath $destination) -and
                ((Get-FileHash -LiteralPath $source).Hash -eq (Get-FileHash -LiteralPath $destination).Hash)) {
                continue
            }
            Copy-Item -LiteralPath $source -Destination $buildPath -Force
        }
    }

    ctest --test-dir $buildPath --output-on-failure
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
