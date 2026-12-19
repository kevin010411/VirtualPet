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

# A v4 frame card can predate the separate menu/collection display lists.
function Test-SceneFixture([string]$Directory, [string]$Table) {
    if (![IO.File]::Exists($Table) -or [IO.File]::Exists((Join-Path $Directory 'scenes.data'))) { return $true }
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Table))
    try {
        $reader.BaseStream.Position = 20
        $directoryOffset = $reader.ReadUInt32()
        $count = $reader.ReadUInt16()
        $stride = $reader.ReadUInt16()
        for ($index = 0; $index -lt $count; $index++) {
            $reader.BaseStream.Position = $directoryOffset + $index * $stride
            if ($reader.ReadUInt16() -in 60,75) { return $false }
        }
        return $true
    } finally { $reader.Dispose() }
}

function Test-DeviceFixture([string]$Path) {
    if ([IO.File]::Exists($Path)) { return (Get-FixtureVersion $Path) -in 44,45,47 }
    $table = Join-Path $Path 'runtime.bin'
    if ([IO.File]::Exists($table) -and (Get-FixtureVersion $table) -notin 44,45,47) { return $false }
    if (!(Test-SceneFixture $Path $table)) { return $false }
    $capture = Join-Path $Path 'capture.data'
    if ([IO.File]::Exists($capture)) {
        $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($capture))
        try {
            if ([Text.Encoding]::ASCII.GetString($reader.ReadBytes(4)) -cne 'VPCG' -or $reader.ReadUInt16() -ne 3) { return $false }
        } finally { $reader.Dispose() }
    }
    $frames = Join-Path $Path 'assets/frames0.data'
    if (![IO.File]::Exists($frames)) { return $false }
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($frames))
    try { return [Text.Encoding]::ASCII.GetString($reader.ReadBytes(8)) -ceq 'VPFRAME4' }
    finally { $reader.Dispose() }
}

function Get-DeviceFixture([string]$Path, [string[]]$Cases = @('.'), [switch]$RequireDevice) {
    $inputPath = (Resolve-Path -LiteralPath $Path).Path
    $singleFile = [IO.File]::Exists($inputPath)
    $sources = if ($singleFile) { @($inputPath) } else {
        foreach ($case in $Cases) { [IO.Path]::GetFullPath((Join-Path $inputPath $case)) }
    }
    $legacy = @($sources | Where-Object { !(Test-DeviceFixture $_) })
    if (!$legacy.Count) { return $inputPath }
    if ($RequireDevice) {
        throw "Regenerate the malformed fixture with the current Web exporter so this case tests its intended error: $($legacy[0])"
    }

    $python = Join-Path $fixtureWeb 'backend/.venv/Scripts/python.exe'
    if (![IO.File]::Exists($python)) { $python = (Get-Command python -ErrorAction Stop).Source }
    $destination = Join-Path $deviceFixtureRun ([Guid]::NewGuid().ToString('N'))
    if ($singleFile) {
        [void][IO.Directory]::CreateDirectory($destination)
        $output = Join-Path $destination 'runtime.bin'
        & $python (Join-Path $fixtureWeb 'scripts/runtime_table.py') $inputPath --device-output $output | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Web could not re-export $inputPath" }
        return $output
    }
    Push-Location -LiteralPath $fixtureWeb
    try {
        for ($index = 0; $index -lt $Cases.Count; $index++) {
            $source = @($sources)[$index]
            $target = [IO.Path]::GetFullPath((Join-Path $destination $Cases[$index]))
            $report = & $python -m scripts.asset_data device-card $source $target
            if ($LASTEXITCODE -ne 0) { throw "Web could not re-export fixture $source. $report" }
        }
    } finally { Pop-Location }
    return $destination
}

function Clear-DeviceFixtures {
    if ((Split-Path -Parent $deviceFixtureRun) -eq $deviceFixtureCache -and [IO.Directory]::Exists($deviceFixtureRun)) {
        Remove-Item -LiteralPath $deviceFixtureRun -Recurse -Force
    }
}
