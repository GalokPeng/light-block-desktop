# Run after build.ps1. Use separate disposable profiles for cold-start verification.
param([ValidateSet('system','en','zh')][string]$Language='system')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'dist/LightBlockDesktop/轻块桌面.exe'
$dest = Join-Path $root ('.local/wallpaper-' + [Guid]::NewGuid().ToString('N'))
$previous = $env:LB_TEST_GALLERY
$previousLanguage = $env:LB_TEST_GALLERY_LANGUAGE
try {
    $env:LB_TEST_GALLERY_LANGUAGE = $Language
    foreach ($phase in @('new','replace')) {
        $data = Join-Path $dest ('lb-gallery-fixture-' + $phase)
        New-Item -ItemType Directory -Path $data | Out-Null
        if ($phase -eq 'replace') {
            # Carry only the catalog, never a pre-existing settings.ini or desktop state.
            $first = Join-Path $dest 'lb-gallery-fixture-new'
            Copy-Item -LiteralPath "$first/preferences.json","$first/media" -Destination $data -Recurse
            New-Item -ItemType Directory -Path "$data/conversions" | Out-Null
        }
        $env:LB_TEST_GALLERY = $phase
        $arguments = '--ui-snapshots "{0}/{1}" --data-dir "{2}"' -f $dest,$phase,$data
        $p = Start-Process -FilePath $exe -ArgumentList $arguments -WindowStyle Hidden -PassThru
        if (!$p.WaitForExit(180000)) {
            $p.Kill()
            throw "Gallery fixture timeout. Evidence in $dest"
        }
        if ($p.ExitCode -ne 0) { throw "Gallery fixture $phase failed. Evidence in $dest" }
        $result = Get-Content -Raw -LiteralPath "$dest/$phase/ui-checks.json" | ConvertFrom-Json
        if (!$result.gallery_integration -or !$result.compact_wallpaper_layout -or !$result.passed) {
            throw "Gallery verification failed. Evidence in $dest"
        }
        Write-Output "Passed $phase in $dest"
    }
} finally {
    $env:LB_TEST_GALLERY = $previous
    $env:LB_TEST_GALLERY_LANGUAGE = $previousLanguage
}
