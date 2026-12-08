[CmdletBinding(DefaultParameterSetName = 'Prebuilt')]
param(
    [Parameter(Mandatory)] [string] $EncorePack,
    [Parameter(Mandatory)] [string] $FH2Mount,
    [Parameter(Mandatory)] [string] $FH3Mount,
    [Parameter(Mandatory, ParameterSetName = 'Prebuilt')] [string] $RuntimeDll,
    [Parameter(Mandatory, ParameterSetName = 'Compile')] [string] $SdkPath
)

$ErrorActionPreference = 'Stop'
$EncorePack = (Resolve-Path -LiteralPath $EncorePack).Path
$FH2Mount = (Resolve-Path -LiteralPath $FH2Mount).Path
$FH3Mount = (Resolve-Path -LiteralPath $FH3Mount).Path
$work = Join-Path $PSScriptRoot 'work'
$upstream = Join-Path $work 'encore-source'
$assets = Join-Path $work 'lineup-assets'
$converter = Join-Path $PSScriptRoot 'converter'
$revision = 'ad4cb0ff9ccba481b2af184c11ed318b8f60e098'

function Invoke-BuildCommand {
    param([string] $Program, [string[]] $ArgumentList)
    & $Program @ArgumentList
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE." }
}

if (!(Test-Path -LiteralPath $upstream)) {
    Invoke-BuildCommand git @('clone', '--no-checkout', 'https://github.com/Charelene/Encore-Launcher.git', $upstream)
}
Invoke-BuildCommand git @('-C', $upstream, 'checkout', '--detach', $revision)
$patch = Join-Path $converter 'encore-fh3.patch'
& git -C $upstream diff --quiet --
if ($LASTEXITCODE -eq 0) {
    Invoke-BuildCommand git @('-C', $upstream, 'apply', $patch)
} else {
    Invoke-BuildCommand git @('-C', $upstream, 'apply', '--reverse', '--check', $patch)
}
$examples = Join-Path $upstream 'crates/encore-fh2-driver/examples'
New-Item -ItemType Directory -Force -Path $examples | Out-Null
Copy-Item -LiteralPath (Join-Path $converter 'fh3_lineup.rs') -Destination $examples

if ($PSCmdlet.ParameterSetName -eq 'Compile') {
    $env:FH3_MOD_SDK = (Resolve-Path -LiteralPath $SdkPath).Path
    Invoke-BuildCommand (Join-Path $work 'build-mod.cmd') @()
} else {
    $inputDll = (Resolve-Path -LiteralPath $RuntimeDll).Path
    $targetDll = Join-Path $work 'EncoreFH3Characters.dll'
    if ($inputDll -ne $targetDll) { Copy-Item -LiteralPath $inputDll -Destination $targetDll }
}

Invoke-BuildCommand cargo @('build', '--manifest-path', (Join-Path $upstream 'Cargo.toml'), '--locked', '--release', '-p', 'encore-fh2-driver', '--example', 'fh3_lineup')
Invoke-BuildCommand (Join-Path $upstream 'target/release/examples/fh3_lineup.exe') @($EncorePack, $FH2Mount, $FH3Mount, $assets)
Invoke-BuildCommand python @((Join-Path $work 'embed-lineup.py'), $assets)
Invoke-BuildCommand python @((Join-Path $work 'package-verified-lineup.py'))
