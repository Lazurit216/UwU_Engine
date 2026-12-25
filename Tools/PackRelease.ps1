[CmdletBinding()]
param([string]$Build = 'build/Lab5')
$ErrorActionPreference = 'Stop'
$Build = (Resolve-Path $Build).Path
$runtime = (Resolve-Path "$PSScriptRoot/../bin/Release-x64/Sandbox").Path
$stage = Join-Path $Build "stage-$([guid]::NewGuid())"
$game = "$stage/Game"
$symbols = "$stage/Symbols"

function Copy-RequiredFile($from, $to, $name) {
    $source = Get-Item -LiteralPath "$from/$name"
    if (!$source.Length) { throw "Empty file: $name" }
    $target = Join-Path $to $name
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    Copy-Item -LiteralPath $source.FullName -Destination $target
}

foreach ($file in @(
    'UwU Engine.exe','UwU_Engine.dll','assimp-vc143-mt.dll',
    'engine_config.json','controls_config.json',
    'Assets/Scenes/scene_test.json','Assets/EditorThemes/Amethyst.lua',
    'Assets/Scripts/player_controller.lua','Assets/Scripts/rotate.lua','Assets/Scripts/rolling_sphere.lua',
    'Assets/Materials/Base.material.json','Assets/Materials/Shiba.material.json','Assets/Materials/CatSphere.material.json',
    'Assets/Models/Shiba/Shiba.obj','Assets/Models/Shiba/Shiba.mtl',
    'Assets/Textures/Shiba_base.png','Assets/Textures/cat.png',
    'Assets/Shaders/Color.hlsl','Assets/Shaders/Lighting.hlsli','Assets/Shaders/phong_test_light.hlsl'
)) { Copy-RequiredFile $runtime $game $file }

$config = Get-Content "$game/engine_config.json" -Raw | ConvertFrom-Json
$config.sandbox.scene = 'Assets/Scenes/scene_test.json'
$config.sandbox.startInPlay = $false
$config | ConvertTo-Json -Depth 20 | Set-Content "$game/engine_config.json" -Encoding utf8NoBOM
foreach ($pdb in 'UwU Engine.pdb','UwU_Engine.pdb') {
    Copy-RequiredFile "$Build/Symbols" $symbols $pdb
}
foreach ($name in 'Game','Symbols') {
    Copy-RequiredFile $Build "$stage/$name" 'build.json'
    Compress-Archive -Path "$stage/$name/*" -DestinationPath "$Build/$name.zip" -Force
}
Write-Host "Release ZIPs in $Build"
