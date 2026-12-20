param(
    [ValidateRange(1,100000)][int]$Switches=1000,
    [ValidateRange(0,1000)][int]$Cycles=10,
    [ValidateRange(0,60000)][int]$DelayMs=25,
    [ValidateRange(1,1000)][int]$CheckEvery=25,
    [ValidateRange(0,600)][int]$ObserveSeconds=0,
    [ValidateRange(0,100)][int]$CloseWindows=0,
    [ValidateRange(0,1000)][int]$TabSwitches=0
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class PreviewStats {
 [DllImport("user32.dll")] public static extern int GetGuiResources(IntPtr process,int kind);
}
"@
$ui=[System.Windows.Automation.AutomationElement]
$scope=[System.Windows.Automation.TreeScope]::Descendants
function Find-Element($window,$prop,$value) {
    $element=$ui::FromHandle([intptr]$window.HWND)
    $element.FindFirst($scope,[System.Windows.Automation.PropertyCondition]::new($prop,$value))
}
function Find-Panel($window) { Find-Element $window $ui::ClassNameProperty 'FolderPreview.Panel' }
function Wait-Result($window,$name,$limit=5000) {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    do {
        try {
            $panel=Find-Panel $window
            if($panel){
                $label=$panel.FindFirst([System.Windows.Automation.TreeScope]::Children,[System.Windows.Automation.Condition]::TrueCondition)
                $text=$label.Current.Name
                if($window.Document.SelectedItems().Item(0).Name -eq $name -and $text -notmatch "上次结果|Previous result" -and $text.StartsWith("$name`n") -and $text.Contains("marker-$name  ") -and $label.Current.BoundingRectangle.Width -gt 0){
                    return $timer.ElapsedMilliseconds
                }
            }
        } catch [System.Windows.Automation.ElementNotAvailableException] {}
        Start-Sleep -Milliseconds 40
    } while($timer.ElapsedMilliseconds -lt $limit)
    $selected=$window.Document.SelectedItems().Item(0).Name
    $hostIds=@((Get-Process prevhost -ErrorAction SilentlyContinue).Id)
    $info=$ui::FromHandle([intptr]$window.HWND).FindAll($scope,[System.Windows.Automation.Condition]::TrueCondition) |
        Where-Object { $_.Current.ClassName -match 'ReadingPane|Preview|Static' -or $_.Current.Name -match '预览|preview' } |
        ForEach-Object { "$($_.Current.ClassName) $($_.Current.Name)" }
    throw "Preview missing or stale after $limit ms ($name), selected=$selected, hosts=$hostIds, hwnd=$($window.HWND), state=$info"
}
function Show-Stats($window,$step) {
    $id=(Find-Panel $window).Current.ProcessId
    if(!$id){throw "Preview panel unavailable for sample $step"}
    Show-HostStats (Get-Process -Id $id) $step
}
function Show-HostStats($p,$step) {
    $p.Refresh()
    if($p.HasExited){ "Host exited at $step"; return }
    $id=$p.Id
    if($p.ProcessName -ne 'prevhost'){throw 'Unexpected preview host'}
    [pscustomobject]@{step=$step;pid=$id;handles=$p.HandleCount;threads=$p.Threads.Count;gdi=[PreviewStats]::GetGuiResources($p.Handle,0);user=[PreviewStats]::GetGuiResources($p.Handle,1);privateKiB=[int]($p.PrivateMemorySize64/1KB);cpuMs=[int]($p.CPU*1000)} | ConvertTo-Json -Compress
}
function Test-Tabs($window,$current,$second) {
    $view=Find-Element $window $ui::AutomationIdProperty 'TabView'
    $tabCondition=[System.Windows.Automation.PropertyCondition]::new($ui::ControlTypeProperty,[System.Windows.Automation.ControlType]::TabItem)
    if($view.FindAll($scope,$tabCondition).Count -ne 1){ throw 'Not a single test tab' }
    $button=Find-Element $window $ui::AutomationIdProperty 'AddButton'
    $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
    Start-Sleep 2
    $new=@($shell.Windows() | Where-Object {$_.HWND -eq $window.HWND -and $_.Document.Folder.Self.Path -ne "$base\first"})
    if($new.Count -ne 1 -or $new[0].Document.Folder.Self.IsFileSystem){throw 'Expected a new Home or This PC tab'}
    $other=$new[0]
    $other.Navigate2($second)
    Start-Sleep 1
    if($other.Document.Folder.Self.Path -ne $second){throw 'Test navigation failed'}
    $otherName=if($current -eq 'D'){'B'}else{'D'}
    $other.Document.SelectItem($other.Document.Folder.ParseName($otherName),29)
    Start-Sleep 1
    for($j=0;$j -lt $TabSwitches;$j++){
        $tabs=$view.FindAll($scope,$tabCondition)
        if($tabs.Count -ne 2 -or $tabs[0].Current.Name -ne "$base\first" -or $tabs[1].Current.Name -ne $second){throw 'Unexpected tabs'}
        $index=$j%2
        $tabs[$index].GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select()
        $expected=@($current,$otherName)[$index]
        $clock=[Diagnostics.Stopwatch]::StartNew()
        do {
            Start-Sleep -Milliseconds 120
            # Background tabs can also have a panel in the accessibility tree.
            $rect=(Find-Panel $window).Current.BoundingRectangle
            $hit=if($rect){$ui::FromPoint([Windows.Point]::new($rect.X+30,$rect.Y+30))}
            $ok=$hit -and $hit.Current.ClassName -eq 'Static' -and $hit.Current.Name.Contains("marker-$expected  ")
        }while(!$ok -and $clock.ElapsedMilliseconds -lt 3000)
        if(!$ok){throw "Tab $j obscured, stale or blank"}
    }
    "Verified $TabSwitches foreground tab switches"
    $tabs=$view.FindAll($scope,$tabCondition)
    if($tabs.Count -eq 2 -and $tabs[1].Current.Name -eq $second){
        $close=$tabs[1].FindFirst($scope,[System.Windows.Automation.PropertyCondition]::new($ui::AutomationIdProperty,'CloseButton'))
        $close.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
        Start-Sleep 1
    }
}
function Open-Fixture($path) {
    Start-Process explorer.exe -ArgumentList "/n,`"$path`""
    for($i=0;$i -lt 50;$i++){
        Start-Sleep -Milliseconds 200
        $matchesFound=@($shell.Windows() | Where-Object {$_.Document.Folder.Self.Path -eq $path})
        if($matchesFound.Count -eq 1){return $matchesFound[0]}
    }
    throw 'Explorer window missing'
}
function Toggle-Pane($window) {
    $button=Find-Element $window $ui::AutomationIdProperty 'PreviewPaneToggleButton'
    $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}
$shell=New-Object -ComObject Shell.Application
$base=Join-Path $PSScriptRoot "build\explorer-$([guid]::NewGuid().ToString('N'))"
$windows=@()
try {
    foreach($group in 'first','second'){
        $root=Join-Path $base $group
        foreach($name in 'A','B','C','D'){
            $dir=New-Item -ItemType Directory -Path "$root\$name\marker-$name" -Force
            [IO.File]::WriteAllBytes("$dir\data.bin",[byte[]]::new(1024*[int][char]$name))
        }
        $w=Open-Fixture $root
        $windows+=$w
        $w.Document.SelectItem($w.Document.Folder.ParseName('A'),29)
        "Initial $group $(Wait-Result $w A) ms"
    }
    if($windows[0].HWND -eq $windows[1].HWND){throw 'Expected independent windows'}
    $a,$b=$windows
    $items=@('A','B','C','D' | ForEach-Object {$a.Document.Folder.ParseName($_)})
    Show-Stats $a 0
    for($i=1;$i -le $Switches;$i++){
        $slot=$i%4
        $a.Document.SelectItem($items[$slot],29)
        Start-Sleep -Milliseconds $DelayMs
        if($i%$CheckEvery -eq 0 -or $i -eq $Switches){
            $name=$items[$slot].Name
            "step=$i settle=$(Wait-Result $a $name)ms"
            if($i%100 -eq 0){
                Show-Stats $a $i
                $null=Wait-Result $b A
            }
        }
    }
    for($j=1;$j -le $Cycles;$j++){
        Toggle-Pane $a
        Start-Sleep -Milliseconds 400
        if(Find-Panel $a){throw "Pane still open at cycle $j"}
        Toggle-Pane $a
        "cycle=$j reopen=$(Wait-Result $a $name)ms"
        if($j%5 -eq 0){ Show-Stats $a "cycle-$j" }
    }
    Show-Stats $a 'end'
    $null=Wait-Result $b A
    $observed=Get-Process -Id (Find-Panel $a).Current.ProcessId
    if($CloseWindows){
        for($j=1;$j -le $CloseWindows;$j++){
            $scratch="$base\close-$j"
            $dir=New-Item -ItemType Directory -Path "$scratch\A\marker-A" -Force
            [IO.File]::WriteAllText("$dir\test.txt","test")
            $w=Open-Fixture $scratch
            $w.Document.SelectItem($w.Document.Folder.ParseName('A'),29)
            $null=Wait-Result $w A
            $tabs=$ui::FromHandle([intptr]$w.HWND).FindAll($scope,[System.Windows.Automation.PropertyCondition]::new($ui::ControlTypeProperty,[System.Windows.Automation.ControlType]::TabItem))
            if($tabs.Count -ne 1 -or $w.Document.Folder.Self.Path -ne $scratch){ throw 'Test window changed' }
            $w.Quit()
            $w=$null
            Start-Sleep -Milliseconds 500
            Show-HostStats $observed "close-$j"
        }
        $null=Wait-Result $a $name
    }
    if($TabSwitches){
        # Open a separate foreground test window; don't use the background tab's text.
        $front=Open-Fixture "$base\first\A"
        $windows+=$front
        $front.Navigate2("$base\first")
        Start-Sleep 1
        if($front.Document.Folder.Self.Path -ne "$base\first"){throw 'Unexpected navigation'}
        $front.Document.SelectItem($front.Document.Folder.ParseName('A'),29)
        $null=Wait-Result $front A
        Test-Tabs $front A "$base\second"
    }
} finally {
    foreach($w in $windows){
        try {
            if($w.HWND -and $w.Document.Folder.Self.Path -and $w.Document.Folder.Self.Path.StartsWith("$base\")){
                $tabs=$ui::FromHandle([intptr]$w.HWND).FindAll($scope,[System.Windows.Automation.PropertyCondition]::new($ui::ControlTypeProperty,[System.Windows.Automation.ControlType]::TabItem))
                if($tabs.Count -eq 1){$w.Quit()}
            }
        }catch{Write-Warning $_}
    }
    "Fixtures: $base"
    if($observed -and $ObserveSeconds){
        for($t=0;$t -le $ObserveSeconds;$t+=5){
            if($t){Start-Sleep 5}
            Show-HostStats $observed "idle-$t"
            if($observed.HasExited){break}
        }
    }
}
