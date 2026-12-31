# Builds and assembles the Lightsynth Collection play folder: dist\LightsynthCollection\ (a local copy
# for your own devices, with Neon's file made from Private\Neon\dash.xex: never publish it; -Public = the release).
#
#   LightsynthCollection.exe        the launcher (build\lightsynth.exe) - the only program in the main folder
#   Psychedelia\                    psychedelia.exe + vice_x64_libretro.dll, game\Psychedelia (1984)(Llamasoft).d64,
#                                   system\ (VICE's own files), licenses\, userdata\
#   Colourspace\                    colourspace.exe + atari800_libretro.dll, game\Colourspace A.atr, system\, ...
#   Virtual Light Machine\          vlm.exe, game\VirtualLightMachine.jag, licenses\, userdata\
#   VLM-2\                          vlm2.exe, game\ (vlm2.dat; the local copy also takes Private\VLM2\nuon.zip,
#                                   the Samsung's firmware - never in the release), licenses\, userdata\
#   art\                           the launcher's panels (tools/launcher_art.py -> Art\panels\)
#   steam_art\                      Steam library art for "Add to Steam" (tools/steam_art.py -> Art\steam\)
#   manuals\                        csp.txt trip.txt neon.txt, read in the launcher (Y)
#   userdata\                       the launcher's (settings, the Lightshow's synths' own userdata, logs)
#   Trip-A-Tron\                    tripatron.exe (our fork, tripatron\build) + game\Trip-A-Tron\ (Private\Trip-A-Tron) +
#                                   licenses\ (tripatron\licenses) + Extras\Trip-A-Tron manual.pdf (Private\manuals)
#   Neon\                           neon\dist\Neon (our fork: neon\Tools\package_portable.ps1), without its logs
#   Neon Rev\                       d3d9.dll (neonrev\build: the launcher puts it beside the user's own Gridrunner
#                                   Revolution while Neon Rev runs) + licenses\
#   licenses\                       ours (LICENSE.txt, MIT-0), THIRD-PARTY-NOTICES.txt (every part, its licence, the
#                                   source), the launcher's SDL, miniaudio, C++/WinRT (each program has its own licenses\)
#   README.txt                      tools\package_readme.txt
#
# Everything comes from this repo (Trip-A-Tron and Neon are independent forks).
# userdata\ (ours, Trip-A-Tron\userdata, Neon\userdata) is kept when the folder is packaged again: your settings
# and saves. The first time, Trip-A-Tron's and Neon's are seeded from Private\seed\trip and \neon (tuned
# settings, copied once from the projects they came from); ours start from defaults (fullscreen on).
# Usage: powershell -ExecutionPolicy Bypass -File tools\package_collection.ps1 [-SkipBuild] [-Public]
#   (-SkipBuild skips all three builds; Neon's is long: neon\Tools\package_portable.ps1 builds and fills neon\dist\Neon)
#   -Public: the release (the disks and manuals go in, Neon's dash.xex is the user's to supply) ->
#   dist\public\LightsynthCollection\ made fresh every time (no userdata kept, no seeded settings), Neon\game\ empty
#   (no neon_core.xex), README without the "Don't share it" line, every file scanned for personal details, and
#   dist\public\LightsynthCollection-<version>.zip. The local copy (dist\LightsynthCollection) is not touched.
param([switch]$SkipBuild, [switch]$Public, [string]$Version = "2.0.2")

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo "build"
$dist = if ($Public) { Join-Path $repo "dist\public\LightsynthCollection" } else { Join-Path $repo "dist\LightsynthCollection" }
if ($Public -and (Test-Path $dist)) { Remove-Item -Recurse -Force $dist }
$tripExe = Join-Path $repo "tripatron\build\tripatron.exe"
$neonSrc = Join-Path $repo "neon\dist\Neon"
$seed = Join-Path $repo "Private\seed"

if (-not $SkipBuild) {
    foreach ($b in @(@("$repo\build.bat", "$build\package_build.log"),
                     @("$repo\tripatron\build.bat", "$repo\tripatron\build\package_build.log"),
                     @("$repo\neonrev\build.bat", "$repo\neonrev\build\package_build.log"))) {
        New-Item -ItemType Directory -Force (Split-Path $b[1]) | Out-Null
        cmd /c "`"$($b[0])`" > `"$($b[1])`" 2>&1"
        if ($LASTEXITCODE -ne 0 -or (Select-String -Path $b[1] -Pattern "FAILED|error:" -CaseSensitive -Quiet)) {
            Write-Error "build failed: see $($b[1])"
        }
    }
    powershell -ExecutionPolicy Bypass -File (Join-Path $repo "neon\Tools\package_portable.ps1")
    if ($LASTEXITCODE -ne 0) { Write-Error "Neon's build / package failed" }
}
if (-not (Test-Path (Join-Path $repo "Art\panels\psy.png"))) {
    python -I (Join-Path $repo "tools\launcher_art.py")
    if ($LASTEXITCODE -ne 0) { Write-Error "launcher_art.py failed" }
}
if (-not (Test-Path (Join-Path $repo "Art\panels\more.png"))) {   # ALSO BY LLAMASOFT
    python -I (Join-Path $repo "tools\more_art.py")
    if ($LASTEXITCODE -ne 0) { Write-Error "more_art.py failed" }
}

# Clear the old folder, keeping the userdata folders.
function Clear-Except([string]$dir, [string[]]$keep) {
    if (-not (Test-Path $dir)) { return }
    Get-ChildItem -LiteralPath $dir -Force | Where-Object { $keep -notcontains $_.Name } |
        Remove-Item -Recurse -Force
}
$programs = @("Psychedelia", "Colourspace", "Virtual Light Machine", "VLM-2", "Trip-A-Tron", "Neon", "Neon Rev")
New-Item -ItemType Directory -Force $dist | Out-Null
Clear-Except $dist (@("userdata") + $programs)
foreach ($p in $programs) { Clear-Except (Join-Path $dist $p) @("userdata") }

function Need([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { Write-Error "missing: $path" }
    return $path
}

# Settings from packages before 2026-11-24 (our programs were in the main folder, their userdata in its userdata\):
# moved into each program's own userdata\ once.
$rootUser = Join-Path $dist "userdata"
foreach ($m in @(@("Psychedelia", "psychedelia"), @("Colourspace", "colourspace"), @("Virtual Light Machine", "vlm"))) {
    $to = Join-Path $dist "$($m[0])\userdata"
    foreach ($old in (Get-ChildItem -LiteralPath $rootUser -Force -ErrorAction SilentlyContinue |
                      Where-Object { $_.Name -eq $m[1] -or $_.Name -like "$($m[1])_*" })) {
        New-Item -ItemType Directory -Force $to | Out-Null
        if (-not (Test-Path -LiteralPath (Join-Path $to $old.Name))) {
            Move-Item -LiteralPath $old.FullName $to
            Write-Host "moved userdata\$($old.Name) to $($m[0])\userdata\"
        }
    }
}

# ours: the launcher in the main folder, each program in its own (exe, core, disk in game\, licences, userdata\)
Copy-Item (Need "$build\lightsynth.exe") (Join-Path $dist "LightsynthCollection.exe")
$ours = @(
    @{ dir = "Psychedelia"; files = @("psychedelia.exe", "vice_x64_libretro.dll");
       disk = "$repo\Private\Psychedelia (1984)(Llamasoft).d64"; system = $true;
       lic = @{ "$repo\third_party\vice-libretro\COPYING" = "VICE-GPL-2.txt";
                "$repo\licenses\mingw-w64-winpthreads-COPYING.txt" = "mingw-w64-winpthreads-COPYING.txt" } },
    @{ dir = "Colourspace"; files = @("colourspace.exe", "atari800_libretro.dll");
       disk = "$repo\Private\Antic Colourspace\Colourspace A.atr"; system = $true;
       lic = @{ "$repo\third_party\libretro-atari800\atari800\COPYING" = "ATARI800-GPL-2.txt";
                "$repo\licenses\mingw-w64-winpthreads-COPYING.txt" = "mingw-w64-winpthreads-COPYING.txt" } },
    @{ dir = "Virtual Light Machine"; files = @("vlm.exe");
       disk = "$repo\VirtualLightMachine.jag"; system = $false;
       lic = @{} }   # (native: no emulator inside since 2026-12-08)
)
# Every folder of ours also gets our licence and the collection's notices (licenses\THIRD-PARTY-NOTICES.txt: what
# each program contains, under which licence, and where the source is).
$common = @{ "$repo\LICENSE" = "LICENSE.txt"; "$repo\licenses\THIRD-PARTY-NOTICES.txt" = "THIRD-PARTY-NOTICES.txt" }
foreach ($o in $ours) {
    $d = New-Item -ItemType Directory -Force (Join-Path $dist $o.dir)
    foreach ($f in $o.files) { Copy-Item (Need "$build\$f") $d }
    $g = New-Item -ItemType Directory -Force (Join-Path $d "game")
    Copy-Item -LiteralPath (Need $o.disk) $g
    if ($o.system) { New-Item -ItemType Directory -Force (Join-Path $d "system") | Out-Null }   # (the core's own files)
    New-Item -ItemType Directory -Force (Join-Path $d "userdata") | Out-Null
    $l = New-Item -ItemType Directory -Force (Join-Path $d "licenses")
    foreach ($k in $o.lic.Keys) { Copy-Item (Need $k) (Join-Path $l $o.lic[$k]) }
    foreach ($k in $common.Keys) { Copy-Item (Need $k) (Join-Path $l $common[$k]) }
    Copy-Item (Need "$repo\third_party\SDL\LICENSE.txt") (Join-Path $l "SDL-zlib.txt")
    Copy-Item (Need "$repo\third_party\miniaudio\LICENSE") (Join-Path $l "miniaudio.txt")
}
# VLM-2: vlm2.exe + vlm2.dat (its effect data, from the RCA's firmware: tools\vlm2_data.py). A whole firmware is never
# ours to ship: the Samsung's (nuon.zip) is an extra the user drops on the launcher (vlm2.exe --install); the local
# copy takes ours.
$v2 = New-Item -ItemType Directory -Force (Join-Path $dist "VLM-2")
Copy-Item (Need "$build\vlm2.exe") $v2
$v2game = New-Item -ItemType Directory -Force (Join-Path $v2 "game")
Copy-Item (Need "$repo\Private\VLM2\vlm2.dat") $v2game
if (-not $Public -and (Test-Path "$repo\Private\VLM2\nuon.zip")) { Copy-Item "$repo\Private\VLM2\nuon.zip" $v2game }
New-Item -ItemType Directory -Force (Join-Path $v2 "userdata") | Out-Null
$l = New-Item -ItemType Directory -Force (Join-Path $v2 "licenses")
foreach ($k in $common.Keys) { Copy-Item (Need $k) (Join-Path $l $common[$k]) }
Copy-Item (Need "$repo\third_party\SDL\LICENSE.txt") (Join-Path $l "SDL-zlib.txt")
Copy-Item (Need "$repo\third_party\miniaudio\LICENSE") (Join-Path $l "miniaudio.txt")
Copy-Item (Need "$repo\licenses\VLM2-Nuon-MIT.txt") $l
Copy-Item (Need "$repo\licenses\miniz-LICENSE.txt") $l

# Neon Rev: our d3d9.dll only (neonrev\build); nothing of the game is ever packaged.
$nr = New-Item -ItemType Directory -Force (Join-Path $dist "Neon Rev")
Copy-Item (Need "$repo\neonrev\build\d3d9.dll") $nr
$l = New-Item -ItemType Directory -Force (Join-Path $nr "licenses")
foreach ($k in $common.Keys) { Copy-Item (Need $k) (Join-Path $l $common[$k]) }

$art = New-Item -ItemType Directory -Force (Join-Path $dist "art")
Copy-Item (Join-Path $repo "Art\panels\*.png") $art
# Steam library art for "Add to Steam" (the launcher's settings menu / key S; tools/steam_art.py -> Art\steam\)
if (-not (Test-Path (Join-Path $repo "Art\steam\capsule_600x900.png"))) {
    python -I (Join-Path $repo "tools\steam_art.py")
    if ($LASTEXITCODE -ne 0) { Write-Error "steam_art.py failed" }
}
$sart = New-Item -ItemType Directory -Force (Join-Path $dist "steam_art")
Copy-Item (Join-Path $repo "Art\steam\*.png") $sart
# the manuals the launcher shows (Y): Colourspace's (its disk B) and Neon's from Private\manuals\, Trip-A-Tron's
# MANUAL.TXT (Piku's transcription) from its disk folder
$man = New-Item -ItemType Directory -Force (Join-Path $dist "manuals")
Copy-Item (Need "$repo\Private\manuals\csp.txt"), (Need "$repo\Private\manuals\neon.txt"), (Need "$repo\Private\manuals\cst.txt") $man
Copy-Item (Need "$repo\Private\Trip-A-Tron\MANUAL.TXT") (Join-Path $man "trip.txt")
New-Item -ItemType Directory -Force (Join-Path $dist "userdata") | Out-Null
$lic = New-Item -ItemType Directory -Force (Join-Path $dist "licenses")   # the launcher's (each program has its own)
Copy-Item (Need "$repo\third_party\SDL\LICENSE.txt") (Join-Path $lic "SDL-zlib.txt")
Copy-Item (Need "$repo\third_party\miniaudio\LICENSE") (Join-Path $lic "miniaudio.txt")
Copy-Item (Need "$repo\licenses\CppWinRT-LICENSE.txt") (Join-Path $lic "CppWinRT-LICENSE.txt")   # (the Lightshow's capture)
foreach ($k in $common.Keys) { Copy-Item (Need $k) (Join-Path $lic $common[$k]) }
$readme = Get-Content -LiteralPath (Need "$repo\tools\package_readme.txt") -Encoding UTF8
if ($Public) { $readme = $readme | Where-Object { $_ -notmatch "Don't share it" } }
$readme = ($readme -join "`r`n").TrimEnd() + "`r`n"
[IO.File]::WriteAllText((Join-Path $dist "README.txt"), $readme, (New-Object Text.UTF8Encoding $false))

# Trip-A-Tron: our fork's program with its disk
$trip = New-Item -ItemType Directory -Force (Join-Path $dist "Trip-A-Tron")
Copy-Item (Need $tripExe) $trip
New-Item -ItemType Directory -Force (Join-Path $trip "game") | Out-Null
Copy-Item -Recurse (Need "$repo\Private\Trip-A-Tron") (Join-Path $trip "game")
# Colourspace ST (tripatron.exe --program=YAK.PRG): Llamasoft's 1991 shareware disk, as it is
$cstDisk = New-Item -ItemType Directory -Force (Join-Path $trip "game\Colourspace ST")
Copy-Item (Need "$repo\Private\colour_space_llamasoft.msa") $cstDisk
Copy-Item -Recurse (Need "$repo\tripatron\licenses") $trip
Copy-Item (Need "$repo\LICENSE") (Join-Path $trip "licenses\LICENSE.txt")   # (our code: MIT-0)
New-Item -ItemType Directory -Force (Join-Path $trip "Extras") | Out-Null
Copy-Item -LiteralPath (Need "$repo\Private\manuals\Trip-A-Tron manual.pdf") (Join-Path $trip "Extras")
$tripUser = Join-Path $trip "userdata"
if (-not (Test-Path $tripUser)) {
    New-Item -ItemType Directory -Force $tripUser | Out-Null
    # (public: a fresh start - Trip-A-Tron's defaults, and it installs itself from TRIP1.TOS on its first run)
    if (-not $Public -and (Test-Path "$seed\trip\settings.txt")) { Copy-Item "$seed\trip\settings.txt" $tripUser }
    if (-not $Public -and (Test-Path "$seed\trip\tripatron")) { Copy-Item -Recurse "$seed\trip\tripatron" $tripUser }
}

# Neon: our fork's play folder, without the logs and userdata (userdata seeded the first time)
$neon = New-Item -ItemType Directory -Force (Join-Path $dist "Neon")
$neonSkip = @("*.bin")
if ($Public) { $neonSkip += @("*.xex", "*.zip", "*.pdb") }   # (the user supplies dash.xex; never ours)
robocopy (Need $neonSrc) $neon /E /XD logs userdata symbols /XF @neonSkip /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { Write-Error "robocopy of Neon failed ($LASTEXITCODE)" }
$global:LASTEXITCODE = 0
New-Item -ItemType Directory -Force (Join-Path $neon "game") | Out-Null
Copy-Item (Need "$repo\LICENSE") (Join-Path $neon "licenses\LICENSE.txt")   # (our code: MIT-0)
$neonUser = Join-Path $neon "userdata"
if (-not (Test-Path $neonUser)) {
    New-Item -ItemType Directory -Force $neonUser | Out-Null
    if ($Public) { }   # (a fresh start)
    elseif (Test-Path "$seed\neon\neon_settings.txt") { Copy-Item "$seed\neon\neon_settings.txt" $neonUser }
}

# what the launcher needs, checked
foreach ($p in "LightsynthCollection.exe", "Psychedelia\psychedelia.exe", "Colourspace\colourspace.exe",
               "Virtual Light Machine\vlm.exe", "VLM-2\vlm2.exe", "VLM-2\game\vlm2.dat", "Trip-A-Tron\tripatron.exe", "Trip-A-Tron\game\Trip-A-Tron\TRIP1.TOS",
               "Trip-A-Tron\game\Colourspace ST\colour_space_llamasoft.msa", "art\cst.png", "manuals\cst.txt",
               "Neon\neon.exe", "Neon Rev\d3d9.dll", "art\vlm.png", "art\vlm2.png", "art\nrev.png") {
    Need (Join-Path $dist $p) | Out-Null
}
$mb = [math]::Round(((Get-ChildItem -Recurse -File $dist | Measure-Object Length -Sum).Sum) / 1MB, 1)
"packaged $dist ($mb MB)"

if ($Public) {
    # Nothing personal may go out: no Xbox file, no logs / saves, no personal names or local paths in any file.
    $bad = Get-ChildItem -Recurse -File $dist | Where-Object {
        $_.Extension -in ".xex", ".bin", ".pdb", ".log", ".zip" -or $_.FullName -match "\\userdata\\." }
    if ($bad) { Write-Error ("not for the public package:`n" + ($bad.FullName -join "`n")) }
    $user = $env:USERNAME
    $needles = @("C:\Users\$user", "C:/Users/$user", "C:\Lightsynth", "C:/Lightsynth", "Private\", "LlamatronRecomp",
                 "Completed Projects")
    foreach ($f in (Get-ChildItem -Recurse -File $dist)) {
        $text = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($f.FullName))
        $wide = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($f.FullName))
        foreach ($n in $needles) {
            if ($text.IndexOf($n, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
                $wide.IndexOf($n, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
                Write-Warning "$($f.FullName.Substring($dist.Length + 1)) contains '$n'"
            }
        }
    }
    $zip = Join-Path (Split-Path $dist) "LightsynthCollection-$Version.zip"
    # Not Compress-Archive: PowerShell 5.1 writes backslashed names, which Linux unzips as one flat mangled name each.
    . (Join-Path $PSScriptRoot "zip_folder.ps1")
    Write-ZipFolder $dist $zip
    $zmb = [math]::Round((Get-Item $zip).Length / 1MB, 1)
    "zipped $zip ($zmb MB)"
}
