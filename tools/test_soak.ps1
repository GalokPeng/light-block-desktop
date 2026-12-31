param([ValidateRange(60,259200)][int]$Seconds=86400,[switch]$IsolateRuntime,[switch]$SteadyVideo)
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
$priorMode=$env:LB_STEADY_VIDEO
try {
    $env:LB_STEADY_VIDEO=if($SteadyVideo){'1'}else{'0'}
    $env:LB_PERFORMANCE_SOAK_SECONDS="$Seconds"
    $probe=Start-Process -FilePath $exe -ArgumentList $arguments -WindowStyle Hidden -PassThru
} finally { $env:LB_PERFORMANCE_SOAK_SECONDS=$previous;$env:LB_STEADY_VIDEO=$priorMode }
$deadline=[datetime]::UtcNow.AddSeconds($Seconds+120)
[ordered]@{pid=$probe.Id;seconds=$Seconds;start=[datetime]::UtcNow.ToString('o');sha256=(Get-FileHash -LiteralPath $exe).Hash} |
    ConvertTo-Json | Set-Content -LiteralPath "$qa/run.json" -Encoding UTF8
Write-Output $qa
. (Join-Path $PSScriptRoot 'performance_sample.ps1')
$lastSample=-1
$skipped=0
$reasons=[ordered]@{invalid=0;incomplete=0;blank=0;read_error=0}
$backends=@{}
$media=[ordered]@{}
foreach($name in 'image','gif','video'){$media[$name]=@{ready=0;valid=0;active=0;idle=0}}
$complete=$false
try {

$stats=[ordered]@{ready=0;active=0;idle=0;no_engine=0;ended=0;unavailable=0}
while(-not $probe.WaitForExit(900)){
    if([datetime]::UtcNow -gt $deadline){
        if(-not $probe.HasExited){$probe.Kill()}
        throw 'Isolated performance test timed out.'
    }
    if(!(Test-Path -LiteralPath "$report.jsonl")){continue}
    $sample=Read-PerformanceSample "$report.jsonl" $reasons
    if(!$sample){$skipped++;continue}
    if($sample.ms -le $lastSample -or !$sample.playback_ready){continue}
    $lastSample=$sample.ms
    $childId=[int]$sample.child_pid
    $stats.ready++
    $state='ended';$value=$null;$matched=0
    $child=Get-Process -Id $childId -ErrorAction SilentlyContinue
    if($child -and !$child.HasExited){
        try{
            $ids=@([int]$probe.Id,$childId)
            $filter=($ids|ForEach-Object {"Name LIKE 'pid_$($_)_%'"}) -join ' OR '
            $pattern='^pid_('+($ids -join '|')+')_'
            $counters=@(Get-CimInstance -ClassName Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine -Filter $filter -OperationTimeoutSec 8 |
                Where-Object {$_.Name -match $pattern -and $null -ne $_.UtilizationPercentage})
            $matched=$counters.Count
            if(!$child.HasExited){
                $state='no_engine'
                if($matched){
                    $value=($counters|Measure-Object -Property UtilizationPercentage -Maximum).Maximum
                    $state=if($value -gt 0){'active'}else{'idle'}
                }
            }
        }catch{$state='unavailable';$_.Exception.Message|Add-Content -LiteralPath "$qa/gpu-unavailable.txt" -Encoding UTF8}
    }
    $stats[$state]++
    $backend=if($sample.backend){[string]$sample.backend}else{'unknown'}
    $backends[$backend]++
    $group=$media[@('image','gif','video')[[int]$sample.phase % 3]]
    $group.ready++
    if($state -in 'active','idle'){$group.valid++;$group[$state]++}
    [ordered]@{ms=$sample.ms;phase=$sample.phase;child_pid=$childId;state=$state;backend=$backend;engines=$matched;max_engine_percent=$value} |
        ConvertTo-Json -Compress | Add-Content -LiteralPath "$qa/gpu.jsonl" -Encoding UTF8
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
    complete=$true;steady_video=$SteadyVideo.IsPresent;skipped_invalid=$skipped;tail_issues=$reasons;decoder_samples=$backends;by_media=$media
    comparable_video=($media.video.ready -ge 10 -and $media.video.valid -ge 0.8*$media.video.ready)
    gpu_samples=$stats
    gpu_coverage_percent=if($stats.ready){[math]::Round(100*($stats.active+$stats.idle)/$stats.ready,2)}else{$null}
}
$summary.passed=($summary.failures -eq 0 -and $result.elapsed_ms -ge $Seconds*1000 -and
    $result.remaining_children -eq 0 -and $result.max_children -le 1 -and $summary.switches -ge $(if($SteadyVideo){1}else{3}) -and
    $summary.private_growth_mib -lt 24 -and $summary.handles_delta -lt 32 -and $summary.gdi_delta -lt 10 -and $summary.user_delta -lt 10)
$summary | ConvertTo-Json | Set-Content -LiteralPath "$qa/summary.json" -Encoding UTF8
$complete=$true
} finally {
    if(!$probe.HasExited){$probe.Kill();[void]$probe.WaitForExit(5000)}
    if(!$complete){
        [ordered]@{complete=$false;passed=$false;skipped_invalid=$skipped;tail_issues=$reasons;decoder_samples=$backends;gpu_samples=$stats;by_media=$media} |
            ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$qa/summary.json" -Encoding UTF8
    }
}
if(-not $summary.passed){throw "Review $qa/summary.json for resource growth or incomplete playback."}
