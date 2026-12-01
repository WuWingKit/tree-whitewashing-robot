param([string]$Python = '', [switch]$Replay)
$ErrorActionPreference = 'Stop'
$taskRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Set-Location -LiteralPath $taskRoot
$taskPythonArgs = @()
if ($Python) { $taskPython = $Python }
elseif (Get-Command py.exe -ErrorAction SilentlyContinue) { $taskPython = 'py.exe'; $taskPythonArgs = @('-3') }
else { $taskPython = 'python.exe' }
& $taskPython @taskPythonArgs -c 'import cv2, numpy'
if ($LASTEXITCODE -ne 0) {
    throw 'Install the dependencies in your Python environment: python -m pip install -r software/sensor_control/requirements.txt'
}
if ($Replay) {
    & $taskPython @taskPythonArgs -m software.sensor_control.replay --output output/sensor-control-replay
} else {
    $taskConfig = Join-Path $PSScriptRoot 'config.local.json'
    if (-not (Test-Path -LiteralPath $taskConfig)) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config.example.json') -Destination $taskConfig
    }
    Write-Host 'Open http://127.0.0.1:8765/ ; starting in observation mode.'
    & $taskPython @taskPythonArgs -m software.sensor_control.server --config $taskConfig
}
if ($LASTEXITCODE -ne 0) { throw "Sensor workstation exited with code $LASTEXITCODE" }
