param([ValidateRange(60,259200)][int]$Seconds=86400,[switch]$IsolateRuntime)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$qa=Join-Path $root ('.local/soak-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $qa | Out-Null
$report=Join-Path $qa 'samples.json'
$profile=Join-Path $qa 'profile'
$exe=Join-Path $root 'dist/LightBlockDesktop/轻块桌面.exe'
# Keep an immutable copy of the test binary for long samples. The application
# loader uses the active UI manifest. No existing data folders are copied.
if($IsolateRuntime -or $Seconds -ge 3600){
    $dist=Split-Path -Parent $exe
    $runtime=Join-Path $qa 'probe'
    $manifest=Get-Content -LiteralPath (Join-Path $dist 'ui-runtime.json') -Raw | ConvertFrom-Json
    $files=@('轻块桌面.exe','ui-current.txt','runtime/media-current.txt','assets/night-drive.jpg','assets/startrail.gif','assets/motion.mp4') +
        @($manifest.files.path | Where-Object {$_ -match '^(?:[\w.+-]+\.dll|qt-plugins/|qt\.conf|ui/)'})
    foreach($file in ($files | Sort-Object -Unique)){
        if($file -match '(^|/)\.\.(/|$)|[:\\]' -or [IO.Path]::IsPathRooted($file)){throw "Invalid runtime file: $file"}
        $target=Join-Path $runtime $file
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $dist $file) -Destination $target
    }
    $exe=Join-Path $runtime '轻块桌面.exe'
}
$arguments=@('--performance-test',$report,'--data-dir',$profile) | ForEach-Object { '"'+$_+'"' }
$previous=$env:LB_PERFORMANCE_SOAK_SECONDS
try {
    $env:LB_PERFORMANCE_SOAK_SECONDS="$Seconds"
    $probe=Start-Process -FilePath $exe -ArgumentList $arguments -WindowStyle Hidden -PassThru
} finally { $env:LB_PERFORMANCE_SOAK_SECONDS=$previous }
$deadline=[datetime]::UtcNow.AddSeconds($Seconds+120)
[ordered]@{pid=$probe.Id;seconds=$Seconds;start=[datetime]::UtcNow.ToString('o');sha256=(Get-FileHash -LiteralPath $exe).Hash} |
    ConvertTo-Json | Set-Content -LiteralPath "$qa/run.json" -Encoding UTF8
Write-Output $qa
$gpuAvailable=$true
$gpuFailures=0
$sampleInterval=5000
while(-not $probe.WaitForExit($sampleInterval)){
    if($Seconds -ge 300){$sampleInterval=61000}
    if([datetime]::UtcNow -gt $deadline){
        if(-not $probe.HasExited){$probe.Kill()}
        throw 'Isolated performance test timed out.'
    }
    if($gpuAvailable -and (Test-Path -LiteralPath "$report.jsonl")){
        try {
            $sample=Get-Content -LiteralPath "$report.jsonl" -Tail 1 | ConvertFrom-Json
            if(-not $sample){continue}
            # Worker PIDs change after the native phase checkpoint. Sample the live process tree.
            $ids=@([int]$probe.Id)+@(Get-CimInstance -ClassName Win32_Process -Filter "ParentProcessId=$($probe.Id)" -Property ProcessId -OperationTimeoutSec 8 | ForEach-Object {[int]$_.ProcessId})
            $filter=($ids | ForEach-Object {"Name LIKE 'pid_$($_)_%'"}) -join ' OR '
            $pattern='^pid_('+($ids -join '|')+')_'
            $counters=@(Get-CimInstance -ClassName Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine -Filter $filter -OperationTimeoutSec 15 |
                Where-Object {$_.Name -match $pattern})
            $gpuFailures=0
            [ordered]@{ms=$sample.ms;engines=$counters.Count;max_engine_percent=($counters | Measure-Object -Property UtilizationPercentage -Maximum).Maximum} |
                ConvertTo-Json -Compress | Add-Content -LiteralPath "$qa/gpu.jsonl" -Encoding UTF8
        } catch {
            $gpuFailures++
            if($gpuFailures -ge 3){$gpuAvailable=$false}
            $_.Exception.Message | Add-Content -LiteralPath "$qa/gpu-unavailable.txt" -Encoding UTF8
        }
    }
}
if($probe.ExitCode -ne 0){throw 'Performance fixture failed.'}
$result=Get-Content -LiteralPath $report -Raw | ConvertFrom-Json
$idle=@($result.samples | Where-Object { $_.phase -eq 12 -and $_.children -eq 0 })
if($idle.Count -eq 0){throw 'No idle samples.'}
$first=$result.samples[0];$last=$idle[-1]
$summary=[ordered]@{
    elapsed_ms=$result.elapsed_ms;switches=$result.ready_switches;failures=$result.failures
    private_growth_mib=[math]::Round(($last.parent_private-$first.parent_private)/1MB,2)
    handles_delta=$last.handles-$first.handles;gdi_delta=$last.gdi-$first.gdi;user_delta=$last.user-$first.user
    peak_total_mib=[math]::Round($result.peak_total_private_bytes/1MB,2)
    cpu_seconds=$result.sampled_cpu_seconds
}
$summary.passed=($summary.failures -eq 0 -and $result.elapsed_ms -ge $Seconds*1000 -and
    $result.remaining_children -eq 0 -and $result.max_children -le 1 -and $summary.switches -ge 3 -and
    $summary.private_growth_mib -lt 24 -and $summary.handles_delta -lt 32 -and $summary.gdi_delta -lt 10 -and $summary.user_delta -lt 10)
$summary | ConvertTo-Json | Set-Content -LiteralPath "$qa/summary.json" -Encoding UTF8
if(-not $summary.passed){throw "Review $qa/summary.json for resource growth or incomplete playback."}
