# Uses a generated pattern only. Does not capture the microphone or desktop.
param([string]$Runtime='')
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
if(!$Runtime){$Runtime=Join-Path $root 'dist/LightBlockDesktop/runtime/recording/ffmpeg.exe'}
$out=Join-Path $root ('.local/encoder-check-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $out -Force|Out-Null
$source=@('-hide_banner','-loglevel','warning','-nostdin','-f','lavfi','-i','testsrc2=size=1280x720:rate=30','-frames:v','45','-an','-threads','2','-filter_threads','2')
$mux=@('-g','30','-movflags','+frag_keyframe+delay_moov+default_base_moof','-flush_packets','1','-f','mp4')
$report=[ordered]@{resolution='1280x720';fps=30;frames=45;hardware='unavailable';software='pending'}
foreach($encoder in @('h264_mf','libx264')){
    $file=Join-Path $out "$encoder.mp4"
    $options=if($encoder -eq 'h264_mf'){@('-pix_fmt','nv12','-c:v','h264_mf','-hw_encoding','1','-b:v','6912000')}else{@('-pix_fmt','yuv420p','-c:v','libx264','-preset','ultrafast','-crf','16')}
    & $Runtime @source @options @mux $file 2> (Join-Path $out "$encoder.log")
    if($LASTEXITCODE -ne 0){
        if($encoder -eq 'h264_mf'){continue}
        throw "Software fallback failed. Inspect $out"
    }
    $progress=& $Runtime -nostdin -hide_banner -loglevel error -xerror -progress pipe:1 -nostats -i $file -f null -
    if($LASTEXITCODE -ne 0 -or $progress -notcontains 'frame=45'){throw "Could not decode all $encoder frames"}
    if($encoder -eq 'h264_mf'){$report.hardware='pass'}else{$report.software='pass'}
}
$report|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $out 'result.json') -Encoding utf8
$report|ConvertTo-Json
Write-Output "Evidence: $out"
