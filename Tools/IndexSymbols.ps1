[CmdletBinding()]
param(
    [Parameter(Mandatory)][string[]]$Symbols,
    [Parameter(Mandatory)][string]$Store,
    [string]$SymStore = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\symstore.exe"
)
$ErrorActionPreference = 'Stop'
foreach ($folder in $Symbols) {
    $source = (Resolve-Path $folder).Path
    $info = Get-Content "$source/build.json" -Raw | ConvertFrom-Json
    foreach ($name in 'UwU Engine.pdb','UwU_Engine.pdb') {
        $pdb = Get-Item -LiteralPath "$source/$name"
        & $SymStore add /f $pdb.FullName /s $Store /t UwU_Engine /v $info.buildId
        if ($LASTEXITCODE -ne 0) { throw "SymStore failed for $name" }
        $indexed = Get-ChildItem -LiteralPath "$Store/$name" -Recurse -File -Filter $name |
            Where-Object { $_.Length -eq $pdb.Length -and (Get-FileHash -LiteralPath $_.FullName).Hash -eq (Get-FileHash -LiteralPath $pdb.FullName).Hash }
        if (!$indexed) { throw "Missing $name in store for $($info.buildId)" }
    }
}
