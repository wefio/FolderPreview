param(
    [string]$Dll="$PSScriptRoot\build\Debug\FolderPreview.dll",
    [string]$Debugger
)
$ErrorActionPreference='Stop'
if(!$Debugger) {
    $Debugger=(Get-Command cdb.exe -ErrorAction SilentlyContinue).Source
    if(!$Debugger) {
        $Debugger=Join-Path (Get-AppxPackage Microsoft.WinDbg).InstallLocation 'amd64\cdb.exe'
    }
}
$dir="$PSScriptRoot\build\Debug"
$test=Join-Path $dir tests.exe
$log=Join-Path $dir "handles-$([IO.Path]::GetFileNameWithoutExtension($Dll)).log"
$commands='!htrace -enable;g;' + ('!htrace -snapshot;g;!htrace -diff;g;' * 4) + 'q'
& $Debugger -y $dir -G -c $commands $test $Dll --leaks *> $log
if($LASTEXITCODE){throw "CDB failed. See $log"}
$report=Get-Content $log -Raw
$control=[regex]::Match($report,'handle positive control: ([0-9a-fA-F]+)')
if(!$control.Success -or $report -notmatch ("Handle = 0x"+$control.Groups[1].Value+" - OPEN")){
    throw "Missing positive control. See $log"
}
if([regex]::Matches($report,'No outstanding handles opened since the previous snapshot were detected').Count -ne 3 -or
   $report -notmatch 'Leak regression passed' -or $report -match 'Failed at [0-9]+'){
    throw "Leak check failed or incomplete. See $log"
}
Select-String -Path $log -Pattern '^Handle tracing enabled|^0x.+ new stack traces|^Handle =|^No outstanding|positive control:|^round |^Leak regression passed' |
    ForEach-Object {$_.Line}
