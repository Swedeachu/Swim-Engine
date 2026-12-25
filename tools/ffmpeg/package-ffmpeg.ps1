# Zips an FFmpeg build (the folder build-ffmpeg.sh wrote, by default the newest one in the
# per-user dependency cache) for SWIM_FFMPEG_PREBUILT_URL, and prints its SHA256. It uploads
# nothing: publish the zip yourself (e.g. as a release asset), then set
# SWIM_FFMPEG_PREBUILT_URL and SWIM_FFMPEG_PREBUILT_SHA256 in cmake/VideoDependencies.cmake.
#
#   powershell -File tools/ffmpeg/package-ffmpeg.ps1 [-Build <folder>] [-Output <file.zip>]
param(
    [string]$Build = "",
    [string]$Output = ""
)

$ErrorActionPreference = "Stop"

if (-not $Build) {
    $Cache = Join-Path $env:USERPROFILE ".swim-engine/deps"
    $Found = Get-ChildItem -Path $Cache -Directory -Filter "ffmpeg-*-windows-x64-msvc" -ErrorAction SilentlyContinue |
        Where-Object { Test-Path (Join-Path $_.FullName "lib/avcodec.lib") } |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $Found) {
        throw "No FFmpeg build in $Cache; pass -Build <folder>."
    }
    $Build = $Found.FullName
}

foreach ($Part in @("include", "lib", "SOURCES.txt", "BUILD.txt")) {
    if (-not (Test-Path (Join-Path $Build $Part))) {
        throw "$Build has no $Part (not a build-ffmpeg.sh output)."
    }
}

if (Get-ChildItem -Path $Build -Recurse -Filter "*.dll") {
    throw "$Build holds DLLs; the archive must be static libraries only."
}

if (-not $Output) {
    $Output = Join-Path (Get-Location) ("swim-" + (Split-Path $Build -Leaf) + ".zip")
}

if (Test-Path $Output) {
    Remove-Item $Output
}

$Items = @("include", "lib", "SOURCES.txt", "BUILD.txt") | ForEach-Object { Join-Path $Build $_ }
Compress-Archive -Path $Items -DestinationPath $Output -CompressionLevel Optimal
$Hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $Output).Hash.ToLowerInvariant()
Write-Host "Archive: $Output"
Write-Host "SHA256:  $Hash"
Write-Host "After uploading it, configure with:"
Write-Host "  -DSWIM_FFMPEG_PREBUILT_URL=<url> -DSWIM_FFMPEG_PREBUILT_SHA256=$Hash"
