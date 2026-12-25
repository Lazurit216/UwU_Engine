[CmdletBinding()]
param([Parameter(Mandatory)][string]$Zip, [int]$TimeoutSeconds = 120)
$ErrorActionPreference = 'Stop'
$dir = Join-Path ([IO.Path]::GetTempPath()) "UwU-Smoke-$([guid]::NewGuid())"
Expand-Archive -LiteralPath $Zip -DestinationPath $dir
$build = Get-Content "$dir/build.json" -Raw | ConvertFrom-Json
if (!$build.buildId -or !$build.sha) { throw 'Missing release identity' }
$scene = (Resolve-Path "$dir/Assets/Scenes/scene_test.json").Path
$process = Start-Process -FilePath "$dir/UwU Engine.exe" -WorkingDirectory $dir -ArgumentList '--smoke-test' -PassThru -WindowStyle Hidden
if (!$process.WaitForExit($TimeoutSeconds * 1000)) {
    $process.Kill()
    throw "Timeout, inspect $dir"
}
if ($process.ExitCode -ne 0 -or (Test-Path "$dir/CrashReports")) {
    throw "Crash or abnormal exit $($process.ExitCode), inspect $dir"
}
$logs = @(Get-ChildItem "$dir/LogsCache/Engine-*.log")
if ($logs.Count -ne 1) { throw "Expected one session log in $dir" }
$log = (Get-Content $logs[0].FullName -Raw).Replace('/', '\')
if (!$log.Contains("SMOKE_PLAY $($build.buildId) $scene") -or
    !$log.Contains("sha=$($build.sha)") -or !$log.Contains('ENGINE Logger Shutdown')) {
    throw "Scene or shutdown not confirmed in $dir"
}
Write-Host "PASS buildId=$($build.buildId) Play=$scene exit=0 no crash reports"
