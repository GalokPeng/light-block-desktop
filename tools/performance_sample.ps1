# Read only complete lines from a bounded tail. The probe appends one ASCII JSON record per write.
function Read-PerformanceSample([string]$Path,$Reasons=$null) {
    try {
        $stream=[IO.File]::Open($Path,'Open','Read','ReadWrite')
        try {
            $count=[int][Math]::Min([long]8192,$stream.Length)
            $stream.Position=$stream.Length-$count
            $bytes=[byte[]]::new($count)
            $lines=[Text.Encoding]::ASCII.GetString($bytes,0,$stream.Read($bytes,0,$count)).Split([char]10)
        } finally { $stream.Dispose() }
        if($Reasons -and $lines[-1].Length){$Reasons.incomplete++}
        for($i=$lines.Length-2;$i -ge 0;$i--){
            if([string]::IsNullOrWhiteSpace($lines[$i])){if($Reasons){$Reasons.blank++};continue}
            if(!$lines[$i].TrimStart().StartsWith('{')){if($Reasons){$Reasons.invalid++};continue}
            try {$row=$lines[$i]|ConvertFrom-Json -ErrorAction Stop} catch {if($Reasons){$Reasons.invalid++};continue}
            if($row -isnot [pscustomobject] -or $row.ms -isnot [long] -or $row.child_pid -isnot [long] -or
                $row.phase -isnot [long] -or $row.playback_ready -isnot [long] -or $row.playback_ready -notin 0,1){if($Reasons){$Reasons.invalid++};continue}
            if($row.playback_ready -and ($row.child_pid -le 0 -or $row.child_pid -gt [int]::MaxValue -or
                $row.phase -lt 0 -or $row.phase -ge 12)){if($Reasons){$Reasons.invalid++};continue}
            return $row
        }
    } catch [IO.IOException] {if($Reasons){$Reasons.read_error++};return}
}
