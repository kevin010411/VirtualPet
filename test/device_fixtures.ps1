# Positive historical exports exercise the current reader after Web recompiles
# their validated records. Keep the original bundle and save identity intact.
$deviceFixtureCache = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../.pio/device-fixtures'))
$deviceFixtureRun = Join-Path $deviceFixtureCache ([Guid]::NewGuid().ToString('N'))
$fixtureWeb = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../../web'))

function Get-FixtureVersion([string]$Path) {
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        if ([Text.Encoding]::ASCII.GetString($reader.ReadBytes(4)) -ne 'VPRT') {
            throw "Missing runtime table signature in $Path"
        }
        return $reader.ReadUInt16()
    } finally { $reader.Dispose() }
}

function Get-DeviceFixture([string]$Path, [string[]]$Cases = @('.'), [switch]$RequireDevice) {
    $inputPath = (Resolve-Path -LiteralPath $Path).Path
    $singleFile = [IO.File]::Exists($inputPath)
    $tables = foreach ($case in $Cases) {
        if ($singleFile) { $inputPath }
        else { Join-Path $inputPath "$case/runtime.bin" }
    }
    $legacy = @($tables | Where-Object { (Get-FixtureVersion $_) -ne 43 })
    if (!$legacy.Count) { return $inputPath }
    if ($RequireDevice) {
        throw "Regenerate the malformed fixture with the current Web exporter so this case tests its intended error: $($legacy[0])"
    }

    $python = Join-Path $fixtureWeb 'backend/.venv/Scripts/python.exe'
    if (![IO.File]::Exists($python)) { $python = (Get-Command python -ErrorAction Stop).Source }
    $destination = Join-Path $deviceFixtureRun ([Guid]::NewGuid().ToString('N'))
    for ($index = 0; $index -lt $Cases.Count; $index++) {
        $target = Join-Path $destination $Cases[$index]
        [void][IO.Directory]::CreateDirectory($target)
        $source = @($tables)[$index]
        $output = Join-Path $target 'runtime.bin'
        if (!$singleFile) {
            Get-ChildItem -LiteralPath (Split-Path -Parent $source) -Force |
                Where-Object Name -ne 'runtime.bin' |
                Copy-Item -Destination $target -Recurse -Force
        }
        if ($source -in $legacy) {
            & $python (Join-Path $fixtureWeb 'scripts/runtime_table.py') $source --device-output $output | Out-Null
            if ($LASTEXITCODE -ne 0) { throw "Web could not re-export fixture $source" }
        } else {
            Copy-Item -LiteralPath $source -Destination $output
        }
    }
    if ($singleFile) { return $output }
    return $destination
}

function Clear-DeviceFixtures {
    if ((Split-Path -Parent $deviceFixtureRun) -eq $deviceFixtureCache -and [IO.Directory]::Exists($deviceFixtureRun)) {
        Remove-Item -LiteralPath $deviceFixtureRun -Recurse -Force
    }
}
