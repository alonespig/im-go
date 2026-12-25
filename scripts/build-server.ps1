param(
    [string]$Output = "bin/goim.exe"
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$serverRoot = Join-Path $repoRoot "server"
Push-Location $serverRoot
try {
    go build -o $Output .
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
