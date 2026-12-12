param([string]$InstallScript, [string]$PackageDirectory)
$ErrorActionPreference='Stop'
$testRoot=Join-Path ([IO.Path]::GetTempPath()) ('r-ime-install-test-'+[Guid]::NewGuid().ToString('N'))
$state=Join-Path $testRoot 'R-IME'
New-Item -ItemType Directory -Path $state | Out-Null
try {
    $manifest=Join-Path $state 'installation.json'
    $original=@{status='installed';version='0.2.0-20000101000000';root=(Join-Path $testRoot 'Programs');directory=(Join-Path $testRoot 'Programs/0.2.0-20000101000000')} | ConvertTo-Json
    Set-Content -LiteralPath $manifest -Value $original
    $runner=Join-Path $testRoot 'simulate-install-failure.ps1'
    @'
param($TestRoot,$InstallScript,$PackageDirectory,$Case)
$env:LOCALAPPDATA=$TestRoot
function Get-WinUserLanguageList {
    if($Case -eq 'language-list'){throw 'Synthetic language list unavailable'}
    [pscustomobject]@{LanguageTag='zh-Hans-CN';InputMethodTips=@()}
}
function Get-WinDefaultInputMethodOverride { $null }
function Start-Process {
    $failed=[pscustomobject]@{ExitCode=42}
    $failed | Add-Member ScriptMethod WaitForExit {}
    return $failed
}
& $InstallScript -SourceDirectory $PackageDirectory -InstallRoot (Join-Path $TestRoot 'Programs') -Version '0.2.0-20000102000000'
'@ | Set-Content -LiteralPath $runner
    $shell=Join-Path $PSHOME $(if($IsWindows){'pwsh.exe'}else{'pwsh'})
    foreach($case in @('elevation','elevation','language-list')) {
        & $shell -NoProfile -File $runner $testRoot $InstallScript $PackageDirectory $case *> (Join-Path $testRoot 'failure.log')
        if($LASTEXITCODE -eq 0){throw 'Simulated system failure unexpectedly succeeded'}
        if((Get-Content -LiteralPath $manifest -Raw).Trim() -ne $original.Trim()){throw 'Failed upgrade replaced the successful installation manifest'}
        $attempt=Get-Content (Join-Path $state 'installation-attempt.json') -Raw | ConvertFrom-Json
        $expectedError=if($case -eq 'language-list'){'Synthetic language list unavailable'}else{'exit 42'}
        if($attempt.status -ne 'failed' -or $attempt.error -notmatch $expectedError){throw "Failed attempt was not retained with its error: $case"}
        if((Get-Content (Join-Path $state 'previous-installation.json') -Raw).Trim() -ne $original.Trim()){throw 'Repeated failure lost the last successful version'}
    }
    'Installer failure recovery: successful version retained after two denied system phases and a failed language query'
} finally {
    $resolved=[IO.Path]::GetFullPath($testRoot)
    $separator=[IO.Path]::DirectorySeparatorChar
    $temp=[IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd($separator)+$separator
    if(!$resolved.StartsWith($temp,[StringComparison]::OrdinalIgnoreCase) -or (Split-Path $resolved -Leaf) -notlike 'r-ime-install-test-*'){throw 'Unsafe test cleanup path'}
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
