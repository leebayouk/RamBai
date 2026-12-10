$ErrorActionPreference = "Stop"

$cmakeText = Get-Content "CMakeLists.txt" -Raw
if ($cmakeText -notmatch 'project\s*\(\s*RamBai\s+VERSION\s+(\d+\.\d+\.\d+)') {
    throw "Could not parse RamBai version from CMakeLists.txt"
}

$version = $Matches[1]
$tag = "v$version"
$distDir = "dist"
$zipName = "RamBai-$tag-x64.zip"
$zipPath = Join-Path $distDir $zipName
$sumsPath = Join-Path $distDir "SHA256SUMS.txt"

cmake -B build -A x64 -DRAMBAI_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

New-Item -ItemType Directory -Force -Path $distDir | Out-Null
Remove-Item -Path $zipPath, $sumsPath -Force -ErrorAction SilentlyContinue
Compress-Archive -Path "build\Release\RamBai.exe" -DestinationPath $zipPath

$hash = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $zipName" | Set-Content -Path $sumsPath -Encoding ascii

git add -A
git commit -m "chore: release $tag"
git tag -a $tag -m "RamBai $tag"
git push origin main --follow-tags

gh release create $tag $zipPath $sumsPath --title "RamBai $tag" --generate-notes
