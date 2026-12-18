$ErrorActionPreference = 'Stop'
$python = Join-Path $PSScriptRoot '../../../web/backend/.venv/Scripts/python.exe'
if (-not (Test-Path -LiteralPath $python)) { throw "Missing Web virtualenv: $python" }
& $python -B "$PSScriptRoot/verify.py" @args
exit $LASTEXITCODE
