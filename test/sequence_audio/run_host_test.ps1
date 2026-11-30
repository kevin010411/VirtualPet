[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$FixtureRoot, [switch]$Silent, [switch]$Disabled, [switch]$Animation, [switch]$MutedFirmware)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../device_fixtures.ps1')
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$testSource = if ($Disabled) { 'test/sequence_audio/test_disabled.cpp' } else { 'test/sequence_audio/test_main.cpp' }
$sources = @($testSource, 'src/audio/SequenceAudio.cpp',
    'src/animation/SequencePlayback.cpp', 'src/animation/AnimationController.cpp',
    'src/animation/BaseAnimationRotation.cpp', 'src/pet/Pet.cpp',
    'src/pet/PetBehaviorRuntime.cpp', 'src/pet/PetBehaviorRuntimeRules.cpp',
    'src/pet/PetStateClassifier.cpp', 'src/pet/RuntimeValueResolver.cpp',
    'src/resources/RuntimeTableBehavior.cpp', 'src/resources/RuntimeTableReader.cpp',
    'src/resources/RuntimeTableBehaviorDecoder.cpp', 'src/resources/RuntimeTablePresentationDecoder.cpp',
    'src/resources/RuntimeTableFile.cpp', 'src/appearance/SdAppearanceLoader.cpp',
    'src/controller/SystemCommandCatalog.cpp', 'src/controller/StatusSetContract.cpp',
    'src/resources/AssetRuntimeContract.cpp', 'src/resources/BundleReader.cpp', 'src/common/CopyResourceName.cpp')
if ($Disabled) {
    $sources = @($testSource, 'src/resources/RuntimeTableBehavior.cpp', 'src/resources/RuntimeTableReader.cpp',
        'src/resources/RuntimeTableBehaviorDecoder.cpp', 'src/resources/RuntimeTablePresentationDecoder.cpp',
        'src/resources/RuntimeTableFile.cpp', 'src/appearance/SdAppearanceLoader.cpp',
        'src/pet/RuntimeValueResolver.cpp', 'src/pet/PetBehaviorRuntimeRules.cpp', 'src/controller/SystemCommandCatalog.cpp',
        'src/controller/StatusSetContract.cpp', 'src/resources/AssetRuntimeContract.cpp',
        'src/resources/BundleReader.cpp', 'src/common/CopyResourceName.cpp')
}
$sources += 'src/common/FirmwareRandom.cpp'
Push-Location $repoRoot
try {
    New-Item -ItemType Directory -Force '.pio' | Out-Null
    & g++ -std=c++17 -O1 -ffunction-sections -fdata-sections '-Wl,--gc-sections' `
        "-DENABLE_SEQUENCE_AUDIO=$([int](-not $Disabled.IsPresent))" "-DFIRMWARE_MUTE=$([int]$MutedFirmware.IsPresent)" `
        -DENABLE_DEATH=1 -DENABLE_GUESS_GAME=0 -DENABLE_COLLECTION_CATALOG=0 `
        -DENABLE_STARTUP_ANIMATION=0 -DENABLE_COMMAND_PREDICT=0 -DENABLE_COMMAND_OUTFIT=0 `
        -DENABLE_APPEARANCE_SELECTION=0 -Itest/sequence_audio -Itest/sd_card_runtime -Itest/animation_scene_playback -Itest/host_stubs -Iinclude `
        @sources -o '.pio/sequence_audio_host.exe'
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $fixtureCases = if ($Disabled) { @('no_audio', 'animation_music') } else { @('.') }
    $FixtureRoot = Get-DeviceFixture $FixtureRoot -Cases $fixtureCases
    $arguments = @((Join-Path $FixtureRoot 'runtime.bin'), (Join-Path $FixtureRoot 'audio.data'))
    if ($Disabled) { $arguments = @((Join-Path $FixtureRoot 'no_audio/runtime.bin'), (Join-Path $FixtureRoot 'animation_music/runtime.bin')) }
    if ($Animation) { $arguments += '--animation' }
    elseif ($Silent) { $arguments += '--silent' }
    & '.pio/sequence_audio_host.exe' @arguments
    exit $LASTEXITCODE
} finally {
    Clear-DeviceFixtures
    Pop-Location
}
