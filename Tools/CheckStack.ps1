[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Dump,
    [Parameter(Mandatory)][string]$Bin,
    [Parameter(Mandatory)][string]$Symbols,
    [string]$Frame = 'DemoDivideByZero',
    [string]$Cdb = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe"
)
$ErrorActionPreference = 'Stop'
$Dump = (Resolve-Path -LiteralPath $Dump).Path
$Bin = (Resolve-Path -LiteralPath $Bin).Path
$Symbols = (Resolve-Path -LiteralPath $Symbols).Path
if (!(Test-Path "$Bin/UwU_Engine.dll") -or !(Test-Path "$Bin/UwU Engine.exe")) {
    throw 'Missing release binaries'
}
if (Get-ChildItem -LiteralPath $Bin -Filter '*.pdb') { throw 'Keep PDBs outside the binary folder' }

# Ignore debugger environment paths. Require exact symbol matches. Read only the
# exception context stack, never a function name echoed by an input command.
Push-Location $Bin
try {
    $lines = & $Cdb -sins -lines -y $Symbols -i $Bin -z $Dump -c '.symopt+ 0x400; .reload /f UwU_Engine.dll; .exr -1; ~#s; .ecxr; .echo STACK_START; kn; .echo STACK_END; q' 2>&1
    if ($LASTEXITCODE -ne 0) { throw "CDB failed: $LASTEXITCODE" }
} finally { Pop-Location }

$stack = $false
$pattern = 'UwU_Engine!(?:UwU_Engine::)?' + [regex]::Escape($Frame) + '(?:\+0x[0-9a-f]+)?\s+\[(.+\.cpp)\s+@\s+([1-9]\d*)\]'
foreach ($line in $lines) {
    $text = "$line".Trim()
    if ($text -eq 'STACK_START') { $stack = $true }
    if ($text -eq 'STACK_END') { break }
    if ($stack -and $text -match $pattern) {
        Write-Host "PASS $Frame $($Matches[1]):$($Matches[2])"
        exit 0
    }
}
$lines | Select-Object -Last 35 | Out-Host
throw "Expected frame with source line not found: $Frame"
