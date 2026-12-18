# Builds build\SuperMeatBoy.apk with the Android tools already on this PC. Downloads nothing.
# Normally started by port.bat / port.py, which produce the generated C in -Gen first.
param([Parameter(Mandatory=$true)][string]$Game, [string]$Gen = '..\work\gen')
$ErrorActionPreference = 'Continue'
Set-Location -LiteralPath $PSScriptRoot
New-Item -ItemType Directory -Force build, build\obj, build\stage\lib\arm64-v8a | Out-Null
$gen = (Resolve-Path -LiteralPath $Gen -ErrorAction SilentlyContinue).Path
if (-not $gen -or -not (Test-Path -LiteralPath "$gen\table.c")) { Write-Host "generated code not found in $Gen (run port.bat, not this file)"; exit 1 }
$log = Join-Path $PSScriptRoot 'build\build_log.txt'
Set-Content -LiteralPath $log "build started $(Get-Date)"
function Say($m) { Write-Host $m; Add-Content -LiteralPath $log $m }
function Fail($m) { Say "BUILD FAILED: $m"; exit 1 }
function Run($exe, $argList) {
  $out = & $exe @argList 2>&1 | ForEach-Object { "$_" }
  if ($out) { $out | ForEach-Object { Say $_ } }
  if ($LASTEXITCODE -ne 0) { Fail "$(Split-Path -Leaf $exe) returned $LASTEXITCODE" }
}
function Newest($dir) { Get-ChildItem -LiteralPath $dir -Directory -ErrorAction SilentlyContinue | Sort-Object { [version]($_.Name -replace '[^\d\.].*$','') } | Select-Object -Last 1 }

$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$env:LOCALAPPDATA\Android\Sdk" }
$ndk = Newest "$sdk\ndk"; $bt = Newest "$sdk\build-tools"
if (-not $ndk -or -not $bt) { Fail "Android NDK or build-tools not found under $sdk" }
$clang = "$($ndk.FullName)\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe"
$jar = "$sdk\platforms\android-34\android.jar"
if (-not (Test-Path $clang)) { Fail "clang not found: $clang" }
if (-not (Test-Path $jar)) { Fail "android.jar not found: $jar" }

$javas = @()
if ($env:JAVA_HOME) { $javas += "$env:JAVA_HOME\bin\java.exe" }
$javas += "$env:ProgramFiles\Android\Android Studio\jbr\bin\java.exe", "$env:LOCALAPPDATA\Programs\Android Studio\jbr\bin\java.exe"
$onPath = Get-Command java.exe -ErrorAction SilentlyContinue
if ($onPath) { $javas += $onPath.Source }
foreach ($p in "$env:ProgramFiles\Java", "$env:ProgramFiles\Eclipse Adoptium", "$env:ProgramFiles\Microsoft", "$env:USERPROFILE\.gradle\jdks") {
  Get-ChildItem -Path "$p\*\bin\java.exe" -ErrorAction SilentlyContinue | ForEach-Object { $javas += $_.FullName }
}
$java = $javas | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $java) { Fail "Java not found (needed to sign the APK)" }
Say "NDK $($ndk.Name), build-tools $($bt.Name), java $java"

# ---- compile
$common = "--target=aarch64-linux-android29 -O1 -fPIC -fno-strict-aliasing -ffp-contract=off -w -D_GNU_SOURCE -I`"$gen`""
$sources = @(Get-ChildItem -LiteralPath $gen -Filter *.c | ForEach-Object { $_.FullName }) + 'app.c', '../host/host.c', '../host/gfx.c', '../host/audio.c'
$jobs = [Math]::Max(2, [int]$env:NUMBER_OF_PROCESSORS - 1)
Say "compiling $($sources.Count) files, $jobs at a time (a few minutes)"
$running = @(); $objs = @(); $failed = @()
function Reap {
  $script:failed += @($script:running | Where-Object { $_.p.HasExited -and $_.p.ExitCode -ne 0 } | ForEach-Object { $_.name })
  $script:running = @($script:running | Where-Object { -not $_.p.HasExited })
}
foreach ($s in $sources) {
  $name = [IO.Path]::GetFileNameWithoutExtension($s); $obj = "build/obj/$name.o"; $objs += $obj
  while ($running.Count -ge $jobs) { Start-Sleep -Milliseconds 300; Reap }
  $p = Start-Process -FilePath $clang -ArgumentList "$common -c `"$s`" -o $obj" -WorkingDirectory $PSScriptRoot -NoNewWindow -PassThru -RedirectStandardError "build\obj\$name.err"
  $null = $p.Handle
  $running += @{ p = $p; name = $name }
  Write-Host "  $name"
}
while ($running.Count) { Start-Sleep -Milliseconds 300; Reap }
if ($failed.Count) { foreach ($n in $failed) { Get-Content "build\obj\$n.err" -TotalCount 30 | ForEach-Object { Say $_ } }; Fail "compile errors in $($failed -join ', ')" }
Say "linking"
Run $clang (@('--target=aarch64-linux-android29', '-shared', '-o', 'build/stage/lib/arm64-v8a/libsmb.so') + $objs + @('-landroid', '-llog', '-lEGL', '-lGLESv3', '-laaudio', '-lz', '-lm'))

# ---- assets: your own game files (copied, the originals are not changed)
Say "collecting game data"
$game = $Game
if (-not (Test-Path -LiteralPath "$game\gamedata.dat")) { Fail "game files not found in $game" }
# (aapt2 -A on Windows stores backslashes in the names, so assets are added with aapt below)
if (Test-Path -LiteralPath build\assets) { Remove-Item -LiteralPath build\assets -Recurse -Force }
$assets = Join-Path $PSScriptRoot 'build\stage\assets'
if (Test-Path -LiteralPath $assets) { Remove-Item -LiteralPath $assets -Recurse -Force }
New-Item -ItemType Directory -Force "$assets\game" | Out-Null
foreach ($f in 'gamedata.dat', 'gameaudio.dat', 'locdb.txt', 'buttonmap.cfg', 'pixel.cache', 'vertex.cache', 'resources') {
  if (Test-Path -LiteralPath "$game\$f") { Copy-Item -LiteralPath "$game\$f" -Destination "$assets\game" -Recurse }
}
Copy-Item "$gen\image.bin", "$gen\imports.txt" -Destination $assets
$list = Get-ChildItem -LiteralPath $assets -Recurse -File | Where-Object { $_.Name -ne 'files.txt' } | ForEach-Object { "$($_.Length) $($_.FullName.Substring($assets.Length + 1).Replace('\','/'))" }
[IO.File]::WriteAllLines("$assets\files.txt", [string[]]$list)

# ---- package and sign
Say "packaging"
# the icon is optional: if its resources fail to compile, the app is still built, with the default icon
$aapt2 = "$($bt.FullName)\aapt2.exe"
$resOk = $false
if (Test-Path -LiteralPath res) {
  $o = & $aapt2 compile --dir res -o build\res.zip 2>&1 | ForEach-Object { "$_" }
  if ($LASTEXITCODE -eq 0) {
    $o = & $aapt2 link -o build\base.apk -I $jar --manifest AndroidManifest.xml build\res.zip 2>&1 | ForEach-Object { "$_" }
    $resOk = ($LASTEXITCODE -eq 0)
  }
  if (-not $resOk) { Say "icon resources failed, building without the icon:"; $o | ForEach-Object { Say $_ } }
}
if (-not $resOk) {
  $plain = (Get-Content -LiteralPath AndroidManifest.xml -Raw) -replace ' android:icon="[^"]*"', ''
  [IO.File]::WriteAllText("$PSScriptRoot\build\manifest_noicon.xml", $plain)
  Run $aapt2 @('link', '-o', 'build\base.apk', '-I', $jar, '--manifest', 'build\manifest_noicon.xml')
}
$entries = @('lib/arm64-v8a/libsmb.so', 'assets/files.txt') + @(Get-Content -LiteralPath "$assets\files.txt" | ForEach-Object { 'assets/' + ($_ -split ' ', 2)[1] })
Push-Location build\stage
Run "$($bt.FullName)\aapt.exe" (@('add', '..\base.apk') + $entries)
Pop-Location
Run "$($bt.FullName)\zipalign.exe" @('-f', '-p', '4', 'build\base.apk', 'build\aligned.apk')
if (-not (Test-Path build\test.keystore)) {
  Run (Join-Path (Split-Path -Parent $java) 'keytool.exe') @('-genkeypair', '-keystore', 'build\test.keystore', '-storepass', 'android', '-keypass', 'android', '-alias', 'smb', '-keyalg', 'RSA', '-validity', '10000', '-dname', 'CN=port test')
}
Run $java @('-jar', "$($bt.FullName)\lib\apksigner.jar", 'sign', '--ks', 'build\test.keystore', '--ks-pass', 'pass:android', '--out', 'build\SuperMeatBoy.apk', 'build\aligned.apk')
Remove-Item build\base.apk, build\aligned.apk -ErrorAction SilentlyContinue
Say ("BUILD OK: {0}\build\SuperMeatBoy.apk ({1:N0} MB)" -f $PSScriptRoot, ((Get-Item build\SuperMeatBoy.apk).Length / 1MB))
