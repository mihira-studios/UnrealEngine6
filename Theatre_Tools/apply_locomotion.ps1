<#
=============================================================================
 apply_locomotion.ps1 - deploy the pinned TheatreLocomotion payload into the fork.

 WHY THIS IS NOT A SUBMODULE
 ---------------------------------------------------------------------------
 Measured 2026-09-08 on the real artefact: 3055 files, 4486 MB / 4.381 GiB
 LOGICAL (Characters 4108 MB, MetaHumans 295, Levels 37, Blueprints 36,
 Audio 11, rest ~1). Measure it with robocopy /L or Measure-Object Length,
 NOT with du against the share: the NAS compresses, so du under-reports by
 about a third (it said 2902 MB) and that figure is wrong. An even earlier
 "172 MB" figure was wronger still, and it justified a plain-submodule +
 Git-LFS design that would have put 4.5 GB of opaque binaries into every
 clone of this fork, forever, irreversibly.

 So the payload lives on the studio share in immutable version directories,
 and git carries only the pin (locomotion.version), the descriptor
 (TheatreLocomotion.uplugin) and this script. Nothing binary enters git.

 VERSION DIRECTORIES ARE IMMUTABLE
 ---------------------------------------------------------------------------
 A pin is worth nothing if the bytes under a version number can change.
 Overwriting a published version means two developers hold different content
 under one number, with no hash and no git record to diff - and when the ABP
 misbehaves for one of them there is nothing to compare. Cut a NEW number for
 every drop, test drops included.

 THE PIN IS READ, NOT DECORATIVE
 ---------------------------------------------------------------------------
 apply_branding.ps1 declares a $Version parameter, never reads it, and is
 passed "UE5.6" on a 5.8 fork. Do not repeat that here: locomotion.version is
 the single source of truth and every path below is built from it.

 STALENESS IS DETECTED, NOT ASSUMED
 ---------------------------------------------------------------------------
 This runs on EVERY setup, not once. /MIR is idempotent, so a no-op costs
 seconds. The deployed payload carries a .locomotion-version stamp; when the
 stamp and the pin disagree the content is re-mirrored AND the developer is
 told to regenerate project files and rebuild - because a payload bump can
 change the plugin's declared dependency set, and stale binaries against new
 content fail SILENTLY (the plugin does not mount, the ABP just goes inert).

 WHEN TO STOP USING THIS
 ---------------------------------------------------------------------------
 The share is a mount dependency, and this studio has already lost a drive
 mid-project (J: -> T:). It is the right trade at 4.5 GB. If the payload ever
 shrinks to a few hundred MB, git transport becomes viable again and removes
 the mount dependency entirely.
=============================================================================
#>

[CmdletBinding()]
param(
    # Engine fork root. Theatre_Setup.bat passes this explicitly; when omitted it
    # is derived from this script's own location, since this script lives at
    # <EngineRoot>\Theatre_Tools\. (apply_branding.ps1 has to take it as a
    # mandatory parameter because it lives in a submodule that could sit
    # anywhere; this one cannot, so prompting for it is pure friction.)
    [string]$EngineRoot,

    # Payload store root. Resolution order: this parameter, then
    # $env:THEATRE_LOCOMOTION_STORE, then the UNC path, then the V: mapping.
    # UNC is preferred over the drive letter: letters differ per machine and per
    # logon session, and do not exist at all for services or build agents.
    [string]$StoreRoot,

    # Overrides the pin in locomotion.version. For testing a drop before
    # committing the bump - not for normal use.
    [string]$Version
)

$ErrorActionPreference = 'Stop'

function Write-Step([string]$Message) { Write-Host "[Locomotion] $Message" }
function Write-Loud([string]$Message) { Write-Host "[Locomotion] $Message" -ForegroundColor Yellow }
function Fail([string]$Message) { Write-Host "[Locomotion] ERROR: $Message" -ForegroundColor Red; exit 1 }

$ToolsDir       = Split-Path $PSCommandPath -Parent
if (-not $EngineRoot) { $EngineRoot = Split-Path $ToolsDir -Parent }
$PinFile        = Join-Path $ToolsDir 'locomotion.version'
$StampName      = '.locomotion-version'
$DescriptorName = 'TheatreLocomotion.uplugin'

# --- 1. The pin -----------------------------------------------------------
if (-not $Version) {
    if (-not (Test-Path -LiteralPath $PinFile)) {
        Fail "No pin file at '$PinFile'. It must contain exactly one version string, e.g. 0.9.0"
    }
    $Version = (Get-Content -LiteralPath $PinFile -TotalCount 1).Trim()
}
if ($Version -notmatch '^\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?$') {
    Fail "Pinned version '$Version' is not a version string (expected X.Y.Z)."
}

# --- 2. The store ---------------------------------------------------------
$Candidates = @()
if ($StoreRoot)                    { $Candidates += $StoreRoot }
if ($env:THEATRE_LOCOMOTION_STORE) { $Candidates += $env:THEATRE_LOCOMOTION_STORE }
$Candidates += '\\nas01\devs\deployments\TheatreLocomotion'
$Candidates += 'V:\deployments\TheatreLocomotion'

$ResolvedStore = $null
foreach ($c in $Candidates) {
    if (Test-Path -LiteralPath $c) { $ResolvedStore = $c; break }
}
if (-not $ResolvedStore) {
    $Tried = ($Candidates | ForEach-Object { "         $_" }) -join "`n"
    Fail @"
Payload store not reachable. Tried, in order:
$Tried
       The locomotion payload lives on the studio share, not in git, so
       \\nas01\devs must be reachable (or V: mapped to it) to set up this fork.
       Set THEATRE_LOCOMOTION_STORE if your site uses a different path.
"@
}

$SourceDir = Join-Path $ResolvedStore "$Version\Engine\Plugins\TheatreLocomotion"
if (-not (Test-Path -LiteralPath $SourceDir)) {
    $Present = @()
    try {
        $Present = Get-ChildItem -LiteralPath $ResolvedStore -Directory -ErrorAction Stop |
                   Select-Object -ExpandProperty Name | Sort-Object
    } catch { }
    $PresentText = if ($Present) { $Present -join ', ' } else { '(none)' }
    Fail @"
Pinned version '$Version' is not on the store.
       Looked for      : $SourceDir
       Versions present: $PresentText
       Either the drop has not been cut yet, or a version directory was
       renumbered without bumping locomotion.version. Version directories are
       IMMUTABLE by policy - fix the pin, never overwrite a published version.
"@
}
if (-not (Test-Path -LiteralPath (Join-Path $SourceDir 'Content'))) {
    Fail "'$SourceDir' has no Content directory - that is not a content-plugin payload."
}

# --- 3. The descriptor ----------------------------------------------------
# Unnecessary.

# --- 4. Mirror ------------------------------------------------------------
$TargetDir = Join-Path $EngineRoot 'Engine\Plugins\TheatreLocomotion'
$StampPath = Join-Path $TargetDir $StampName

$PriorVersion = $null
if (Test-Path -LiteralPath $StampPath) {
    $PriorVersion = (Get-Content -LiteralPath $StampPath -TotalCount 1).Trim()
}

Write-Step "version: $Version"
Write-Step "source : $SourceDir"
Write-Step "target : $TargetDir"
if ($PriorVersion) { Write-Step "current: $PriorVersion" }

New-Item -ItemType Directory -Path $TargetDir -Force | Out-Null

# /MIR is idempotent AND self-cleaning: without it, an asset deleted or renamed
# upstream lingers in the target forever, and a stale uasset that still resolves
# is genuinely nasty to chase. The stamp file is written by this script rather
# than mirrored, so it must be excluded or /MIR deletes it as an extra. The
# .uplugin is NOT excluded: the payload owns it, so it has to come across.
# The paths are NOT pre-quoted. PowerShell quotes native-command arguments
# itself when they are passed as an array, so embedding literal double quotes
# hands robocopy a path WITH quotes in it and it exits 16 (usage error) —
# inherited from apply_branding.ps1's Copy-Item idiom, where quoting is a
# PowerShell concern rather than an argv one.
$RoboArgs = @(
    $SourceDir, $TargetDir,
    '/MIR', '/MT:16', '/R:2', '/W:2',
    '/XF', $StampName,
    '/NFL', '/NDL', '/NJH', '/NJS', '/NP'
)

$null = & robocopy @RoboArgs
$RoboExit = $LASTEXITCODE

# ROBOCOPY EXIT CODES ARE A BITMASK, NOT A STATUS. 0 = nothing needed copying,
# 1 = files copied, 2 = extras removed, 4 = mismatches. Anything below 8 is
# success; only >= 8 is a real failure. The obvious '-ne 0' check would fail the
# whole of Setup.bat on a perfectly successful copy.
#
# EXPECT 2 ON EVERY RUN AFTER THE FIRST, FOREVER. The .locomotion-version stamp
# is a destination file with no source counterpart, so /MIR tallies it under
# Extras (1 file, 7 bytes) even though /XF stops it being deleted — verified by
# the stamp surviving repeated runs. A steady 2 here is health, not a warning.
if ($RoboExit -ge 8) {
    Fail "robocopy failed with exit code $RoboExit."
}

# --- 5. Descriptor check + stamp ------------------------------------------
# The payload owns the .uplugin, so it is checked here rather than supplied from
# git. Three lines, and they buy a lot: a content directory with no descriptor,
# or one UE cannot parse, does not mount — and it fails SILENTLY. The content
# simply never appears and every reference into it resolves to nothing, which
# looks exactly like a broken ABP from inside the editor. The payload shipped
# precisely that bug on 2026-09-07 ("Plugins" opened with { and closed with ]).
$DescriptorPath = Join-Path $TargetDir $DescriptorName
if (-not (Test-Path -LiteralPath $DescriptorPath)) {
    Fail "Payload has no $DescriptorName - UE will not mount a content directory without one."
}
try {
    $Descriptor = Get-Content -LiteralPath $DescriptorPath -Raw | ConvertFrom-Json
} catch {
    Fail "$DescriptorName in the payload is not valid JSON: $($_.Exception.Message)"
}
if ($Descriptor.CanContainContent -ne $true) {
    Fail "$DescriptorName does not set CanContainContent:true - UE will mount no content from it."
}

Set-Content -LiteralPath $StampPath -Value $Version -Encoding ASCII

$SizeMB = [int]((Get-ChildItem -LiteralPath $TargetDir -Recurse -File | Measure-Object Length -Sum).Sum / 1MB)
Write-Step "done   : ${SizeMB} MB deployed (robocopy $RoboExit)"

# --- 6. Rebuild warning ---------------------------------------------------
# On a first clone this runs from Setup.bat, before GenerateProjectFiles and
# before any build, so the payload is present when UBT resolves plugins and the
# declared dependencies compile as part of that first build. Nothing to warn
# about. An EXISTING build is the problem case: content just changed underneath
# binaries compiled against the old dependency set, and that fails silently.
if ($PriorVersion -and $PriorVersion -ne $Version) {
    Write-Loud ""
    Write-Loud "  PAYLOAD CHANGED: $PriorVersion -> $Version"
    Write-Loud "  Run GenerateProjectFiles.bat and REBUILD before launching."
    Write-Loud "  A payload bump can change the plugin's declared dependencies, and"
    Write-Loud "  stale binaries against new content fail silently."
    Write-Loud ""
}

exit 0
