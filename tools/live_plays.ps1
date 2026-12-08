$dataDir = if ($env:MIDNIGHT_DIR) { $env:MIDNIGHT_DIR } else { Join-Path $env:APPDATA 'Midnight' }
$path = Join-Path $dataDir 'plays.jsonl'
$Host.UI.RawUI.WindowTitle = 'Midnight live plays'
Write-Host "Watching $path" -ForegroundColor DarkGray
Write-Host 'A song is written when it ends or you skip it. Plays need 30 s.' -ForegroundColor DarkGray

while (-not (Test-Path $path)) { Start-Sleep -Seconds 1 }

Get-Content $path -Wait -Tail 5 -Encoding UTF8 | ForEach-Object {
    try { $p = $_ | ConvertFrom-Json } catch { return }
    $heard = [math]::Round($p.listened)
    $length = [math]::Round($p.duration)
    $counted = $heard -ge [math]::Min(30, $length)
    $finished = $length -gt 0 -and ($heard / $length) -ge 0.8
    $verdict = if (-not $counted) { 'SKIP    ' } elseif ($finished) { 'FINISHED' } else { 'PLAY    ' }
    $color = if (-not $counted) { 'Yellow' } elseif ($finished) { 'Green' } else { 'Cyan' }
    $time = [DateTimeOffset]::FromUnixTimeSeconds([long]$p.at).LocalDateTime.ToString('HH:mm:ss')
    Write-Host ("{0}  {1}  {2,3}s / {3,3}s  {4} - {5}  [{6}, {7} bpm]" -f $time, $verdict, $heard, $length, $p.artist, $p.title, $p.genre, $p.bpm) -ForegroundColor $color
}
