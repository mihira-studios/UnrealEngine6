# ADR 31 — Launcher-Owned Boot Splash (Suppress + Replace, Zero Engine Files)

**Status:** Accepted — project lead directed the pivot 2026-08-21 after the interim engine-patch
approach was reverted (commit `368abacd3e7f` rolled back the same day).
**Context version:** UE 5.8.0, this checkout. Verification performed 2026-08-21 against
`Engine/Source/Runtime/ApplicationCore`, `Engine/Source/Runtime/PreLoadScreen`,
`Engine/Source/Runtime/Launch`, and `Engine/Source/Programs/UnrealBuildTool`.
**Supersedes:** the reverted `RegisterUserSplashFont` engine hook. No part of that approach survives.

## Context

Theatre.exe must show branded boot feedback. The window is long: a cold USD load (mesh + Nanite +
DDC build of a full shot) blocks the game thread for tens of seconds — see the existing comment at
`TheatreEditorRun.cpp:590`. A static image with no status text reads as a hang for that whole period.

The designer's spec (Figma): Inter Medium, size 10, letter spacing 0.2px, `#ffffff` @ 100%,
horizontally centered.

## Verification

1. **The native splash cannot meet that spec, and is not extensible enough to be made to.**
   `Engine/Source/Runtime/ApplicationCore/Private/Windows/WindowsPlatformSplash.cpp`:
   - Fonts are three GDI handles built from `GetStockObject(DEFAULT_GUI_FONT)` with hardcoded
     `lfHeight` 11/12/18; face name is settable only by editing the file (Epic ships the
     `StringCchCopy(... TEXT("Roboto"))` lines commented out).
   - Alignment is `SetTextAlign(hdc, TA_LEFT | TA_TOP | TA_NOUPDATECP)` + `TextOut(..., TextRect.left,
     TextRect.top, ...)`. **Centering is not expressible.** The word-wrap path is `DT_LEFT` too.
   - Letter spacing has no representation. GDI tracking is `SetTextCharacterExtra()`, **integer pixels**
     — 0.2px rounds to 0.
   - Color is three hardcoded constants (`RGB(160,160,160)` / `RGB(180,180,180)` / `RGB(255,255,255)`).
   - `UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE` defaults to `1`: every string is drawn **eight times in pure
     black** at ±1px offsets before the foreground pass. At ~10px this visibly fattens the type.
   - The window is created at the raw bitmap size (`const int32 WindowWidth = bm.bmWidth;`) with no DPI
     handling, and the four stock text rects are hardcoded offsets from the bitmap edges.
   - Two traps found by experiment, both load-bearing: `StartSetSplashText` guards on
     `GSplashScreenText[InType].IsEmpty()`, so **`FText::GetEmpty()` does not suppress a stock slot** —
     "blank" and "unset" are the same state and the engine default is written over it. And
     `StartupProgress` is re-set at runtime from `FeedbackContextEditor.cpp:561,698` on the live splash,
     bypassing that guard entirely, so no pre-set value can hold it.
   - `RegisterUserSplashText` (User1..User6) *does* give additive placement — caller-supplied rects —
     but inherits every limitation above. Placement alone was not enough.

2. **The engine's supported custom-startup-screen extension point is hard-gated off for this target.**
   `Runtime/PreLoadScreen/Private/PreLoadScreenManager.cpp:718`:
   ```cpp
   bool bEnabled = !GIsEditor && !IsRunningDedicatedServer() && !IsRunningCommandlet() && GUseThreadedRendering;
   ```
   TheatreEditor is `TargetType.Editor` running `UUnrealEdEngine`, so `GIsEditor` is true,
   `ArePreLoadScreensEnabled()` returns false, `Create()` no-ops (line 52), `Get()` returns null, and any
   registered screen is **silently** inert — no error, no log. This is the second instance of the
   pattern already recorded for `EditorInit()`: a stock feature simply absent in this shell.
   `FPlatformSplash` is a typedef to a concrete struct with no virtuals, so there is no interception
   point there either.

3. **Suppression of the native splash is fully supported and additive.** `Show()` early-outs on
   `FParse::Param(FCommandLine::Get(), TEXT("NOSPLASH"))` (line ~706, alongside the
   `WindowsApplication.ShowSplash` CVar). The predicate is re-evaluated on **every** `Show()` call, so it
   also suppresses `FeedbackContextEditor.cpp:557`'s mid-session re-show — a CVar would not be as
   durable. The command line that matters is the one passed to `GEngineLoop.PreInit`
   (`TheatreEditorRun.cpp:508-509`), because `PreInit` re-`Set`s `FCommandLine` internally; the earlier
   `FCommandLine::Set` at line 425 is **not** what `Show()` parses.

4. **DPI awareness is NOT established at process start for this target — it is set mid-boot, and that
   visibly resizes any window created before it.** *(Corrected 2026-08-21 after QA #1 reported the splash
   appearing huge and then shrinking. The original text of this item claimed the opposite; it was based on
   reading that UBT sets `ManifestFile` without reading the `switch (Target.Type)` that gates the
   `-dpiaware` variant. The QA symptom disproved it.)*
   - `UEBuildWindows.cs:1504-1522` appends the `-dpiaware` suffix **only** for `TargetType.Game` /
     `TargetType.Client`, and only under `bForceHighDPIInGameMode`. `TargetType.Editor` falls through the
     switch, so Theatre.exe gets `Engine/Build/Windows/Resources/Default-Win64.manifest`, which contains
     **no DPI declaration whatsoever** (verified by inspection).
   - The process therefore starts DPI-unaware and Windows DPI-virtualizes early windows: a request for the
     art's pixel size is stretched by the monitor scale factor (1440x640 → 2160x960 at 150%).
   - Awareness is set later, imperatively, by `FSlateApplication::Create`
     (`SlateApplication.cpp:1035`) → `FPlatformApplicationMisc::SetHighDPIMode`
     (`WindowsPlatformApplicationMisc.cpp:292`), which calls
     `SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE)` after checking current awareness. At that
     moment virtualization stops and any live window snaps to true pixels.
   - Consequence: a pre-engine splash **must** establish awareness itself, before creating its window.
     See D4a.

5. **Required system libraries are not all linked by default.** `UEBuildWindows.cs:2076-2113` links
   `gdi32.lib`, `ole32.lib`, `user32.lib`, `dwmapi.lib` globally. `d2d1.lib`, `dwrite.lib`, and
   `windowscodecs.lib` are **not**. Prior art for adding them exists both as a `.Build.cs` entry
   (`Text3DEditor.Build.cs:35`, `PublicAdditionalLibraries` + `Target.WindowsPlatform.DirectXLibDir`) and
   as a source pragma (`WindowsPlatformSplash.cpp` itself uses
   `#pragma comment(lib, "windowscodecs.lib")`).

6. **Branding assets have an established home and deployment path.** `External/TheatreBranding` is a git
   submodule (`https://github.com/mihira-studios/TheatreBranding.git`) mirroring the engine tree
   (`Engine/Content/Splash/`, `Engine/Content/Slate/Starship/Common/`, `Engine/Build/Windows/Resources/`),
   applied by `tools/apply_branding.ps1 -EngineRoot <path>`. The repo root `.gitignore:17` is `*`
   (ignore-everything, whitelist-by-negation) and `:222` is `Content/`, so engine and plugin `Content/`
   trees are not directly trackable — the submodule + script *is* the mechanism, not a workaround.
   `apply_branding.ps1` already copies `Engine/Content/Splash/*` with `-Recurse`, so subdirectories under
   it are deployed with no script change.

## Decisions

**D1 — Suppress the native splash from our own command line.** Append `-NOSPLASH` to the string passed
to `GEngineLoop.PreInit` at `TheatreEditorRun.cpp:508-509`. No engine file, no CVar, and durable against
mid-session re-show. Failure mode if wired to the wrong string: two splashes — immediately visible.

**D2 — Draw our own splash in `TheatreEditorLauncher`, on its own thread.** `FTheatreSplash`
(`Private/TheatreSplash.{h,cpp}`) owns a Win32 window created *on the thread that pumps it*, matching the
engine's own splash topology for the same reason: it keeps repainting while the game thread is blocked
inside a multi-second USD/Nanite/DDC call. This is why a Slate-based screen cannot serve — Slate is driven
by the thread that is stuck.

*Corollary rule:* status text is pushed from the game thread, so `SetStatus()` must be called **before**
each long operation, never after. A status set after the fact never renders.

**D3 — Direct2D + WIC for the image, DirectWrite for text.** DirectWrite loads the font **from a file**
(see the API correction below), so there is no
system install, no `AddFontResourceEx`, and no GDI family-name guessing — the class of bug that produced
`TEXT("Inter 18pt 18pt Medium")` in the reverted commit is structurally impossible here. `SetCharacterSpacing`
(via `IDWriteTextLayout1`) covers the 0.2px tracking; `DWRITE_TEXT_ALIGNMENT_CENTER` covers centering; color
and alpha are free. Every item of the designer's spec is satisfiable.

*API correction, S3 build failure 2026-08-21:* the font-set path this decision originally named
(`IDWriteFactory5` / `IDWriteFontSetBuilder`) **is not reachable from this target**. UBT defines
`NTDDI_VERSION` as `TargetWindowsVersion << 16` (`UEBuildWindows.cs:493-497`) = `NTDDI_WIN10`, and those
interfaces live behind `#if NTDDI_VERSION >= NTDDI_WIN10_RS2/RS3/RS4` (`dwrite_3.h:2045, 2402, 3490`);
`dwrite_3.h` does not even self-compile at that level (its `DWRITE_RENDERING_MODE1` enum fails first).
Raising `WindowsPlatform.TargetWindowsMinorVersion` was **rejected**: the property is
`[RequiresUniqueBuildEnvironment]`, so it forces a separate build environment for every engine module —
precisely what this target's "never force an engine rebuild" rule exists to prevent, and an absurd price
for a splash font.
Replaced with the **ungated** equivalent from `dwrite.h`, which carries no `NTDDI` conditionals whatsoever:
`RegisterFontCollectionLoader` + `CreateCustomFontCollection` (4747, 4733) driven by a minimal
`IDWriteFontCollectionLoader` / `IDWriteFontFileEnumerator` pair over our single file, with
`CreateFontFileReference` on the **base** factory (4775 — it was never a Factory5 method; that was the
original error). `IDWriteTextLayout1` for letter spacing comes from `dwrite_1.h`, also ungated. Net effect
on the decision: none. Same capability, same file, no build-config change.
*Refcount hazard for the two hand-written COM classes:* they are born at refcount **zero**, because UE's
`TComPtr` AddRefs in its raw-pointer constructor (`COMPointer.h:36-43`); starting at one and wrapping in a
`TComPtr` leaks. Noted in the code so it does not get "fixed".

*Implementation note added at S3:* the family name is **read back out of the collection**
(`GetFontFamilyCount` → `GetFontFamily(0)` → `GetFamilyNames()` → localized string) rather than hardcoded.
That is what makes this decision's "structurally impossible" claim actually true — hardcoding is precisely how
the reverted commit ended up asking GDI for `TEXT("Inter 18pt 18pt Medium")`. The resolved name is logged once.
Font loading is best-effort and falls back to Segoe UI: a missing font costs the typeface, never the splash.

*Scope revision:* the static lines (title, version, copyright) are rendered live rather than baked into the
art, at the lead's direction. This is the better call now that DirectWrite is in place — a version bump no
longer needs a re-export from the designer. The rejected-alternative note about baking still holds for
anything genuinely static and typographically complex.

**D4 — Blit 1:1 pixels in v1.** The D2D render target is created with an explicit 96.0 DPI so DIPs equal
physical pixels and the raster is never resampled, and text sizes in DIPs equal Figma px. Consequence: on
a 150%-scaled display the splash occupies less physical area rather than scaling up. Given the art is
already 1440x640 (roughly 2x the stock 720x370), this is the right default; DPI-proportional scaling is a
deliberate follow-up gated on QA on a scaled monitor, not a v1 requirement. **Open — see D4b.**

**D4a — The splash establishes process DPI awareness itself, before creating its window.**
`FTheatreSplash::Show()` calls `SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE)`,
resolved by `GetProcAddress` from `user32.dll` (globally linked; the declaration is SDK-version gated, and
`SetProcessDpiAwareness` would pull in `shcore.lib`, which is not). This is the *same* awareness level the
engine sets at `SlateApplication.cpp:1035`, only earlier — end state identical, jump eliminated.
Deliberately **V1, not V2**: PerMonitorV2 also changes non-client-area scaling process-wide, a behaviour
change this fix does not need and which Theatre's custom window chrome has never been tested against.
Failing harmlessly when awareness is already established (`ERROR_ACCESS_DENIED`) is correct — that case
means there is nothing to fix.
*Alternative considered:* set `WindowsPlatform.ManifestFile` to the `-dpiaware` manifest in
`TheatreEditor.Target.cs`. Declarative and also resync-proof, but it imposes PerMonitorV2 on the whole
application from process start — a wider blast radius than the defect warrants. Kept as a fallback if the
`GetProcAddress` path ever proves unavailable.

**D4b — DPI-proportional sizing. RESOLVED (b), project lead, 2026-08-21.** The splash must occupy the same
relative screen area on every monitor, so D4's 1:1 policy is superseded: the layout is authored in **DIPs**,
the render target is created at the *monitor's* DPI (not 96), and the window's pixel size is the DIP layout
multiplied by that same scale. One consequence, accepted: every text size and rect below is now
resolution-independent and needs no per-display tuning.

Layout space is derived as `AssetPixels / BackgroundDesignScale`, a declared constant, rather than assumed
equal to the asset's pixel size. That indirection is what lets a sharper re-export drop in later without
moving a single text coordinate — bump the constant to 2.0 for a true 2x asset and the DIP layout is
unchanged.

**Caveat recorded against the obvious "just use the master" move:** `TheatreBranding` holds a 2504x1252
master, but that is **2.00:1** against the live asset's **2.25:1**. It is a different *crop*, not a
higher-resolution version of the same image, so it cannot be substituted by changing
`BackgroundDesignScale` alone — it would letterbox or distort. A sharp 2x asset means re-exporting the
2.25:1 crop at 2880x1280.

**D5 — Link via source pragma, not `.Build.cs`.** `#pragma comment(lib, "d2d1.lib")` / `"dwrite.lib"` /
`"windowscodecs.lib"` inside the implementation file. Keeps the whole feature to one translation unit and
follows the precedent of the very file being replaced. (`.Build.cs` via `DirectXLibDir` remains available
if explicit linkage is later preferred.)

**D6 — Assets ship in `TheatreBranding`, not the engine or plugin repo.** `Engine/Content/Splash/TheatreSplash.png`
and `Engine/Content/Splash/Fonts/Inter-Medium.ttf` are authored in the submodule and deployed by the
existing `apply_branding.ps1` (already `-Recurse` over `Splash/*`, so no script edit). Runtime resolution is
`FPaths::EngineContentDir() / TEXT("Splash/...")`, which is path math available before `PreInit`. This keeps
one home for all chrome and requires no `.gitignore` change of any kind.

**D7 — Reverse the taskbar-label leak for free.** With no engine splash window, `GSplashScreenAppName`
(assigned unconditionally to `"Unreal Editor - <ProjectName>"` at `WindowsPlatformSplash.cpp:817`, pushed via
`SetWindowText` at :697) never reaches a window. Our window sets its own title, so alt-tab and the taskbar
read "Theatre" during boot. The `SetSplashText(GameName, ...)` pair at `TheatreEditorRun.cpp:427-428` is
deleted as dead code.

**D8 — The progress bar is milestone-anchored with bounded creep, never a step counter.** Added at the
lead's request, 2026-08-21.

The naive implementation — one quarter of the bar per boot milestone — would be actively worse than no bar:
the four stages differ by more than an order of magnitude in duration (`PreInit` and `Init` dominate a cold
boot; the content mount and window build are near-instant), so the bar would freeze at 25% for tens of
seconds and read as a hang. That is the same failure the status line exists to prevent.

Mechanism instead: each stage declares a **progress floor** via `SetStage(Text, Floor)`; between floors the
displayed value eases exponentially toward `Floor + 0.15` and **stops there**. Properties this buys:
  - Always visibly moving, so the window never looks frozen.
  - Structurally incapable of claiming more than one stage of progress beyond observed reality — no invented
    ETA, no calibration data, nothing to go stale.
  - An overrunning stage shows as the bar easing to a halt. That is *information* about the boot, not a lie
    about it.
  - Monotonic: the floor is clamped forward on write, so no caller can rewind the bar.

The floors are **estimates of relative cost, not measurements**, and are labelled as such at the call sites.
A persisted last-boot duration driving smoother pacing was considered and deferred — it needs file I/O
before `PreInit` (where engine subsystem readiness is not a safe assumption) and buys polish, not honesty.

**D8a — Floors alone were insufficient; the long phases needed a real signal.** *(Revised after QA
2026-08-21: the bar stalled at 0.60 for the whole of `GEngineLoop.Init()`, then snapped to done as the
window closed.)* Three defects, all mine:
  - **Only stage *entries* were marked.** Nothing announced that `PreInit` or `Init` had *finished*, so the
    bar sat at one stage's ceiling through the longest work in the boot. Phase exits are now marked too.
  - **`FEditorFileUtils::LoadMap` (`TheatreEditorRun.cpp:585`) was an unmarked long operation** — a full
    template-level load with no stage at all.
  - **The bar was never seen completing.** The window was destroyed at whatever fraction the last stage
    reached. `Hide()` now snaps the floor to 1.0, invalidates, and holds ~120ms so completion is visible;
    without it the bar reads as having given up rather than finished.

The structural fix is a continuous signal inside the dominant phases: `FModuleManager::OnModulesChanged`
fires once per module load, several hundred times across `PreInit` + `Init`, and is the only fine-grained
signal that exists that early. It drives `SetProgress` (floor-raising, no text change) across the 0.05→0.68
span, turning the stall into real movement — and it is *actual work counted*, not interpolation.
`ExpectedModuleLoads` is an explicit calibration constant with the true count logged once `Init` returns;
both error directions are safe (undershoot parks at the ceiling, overshoot moves slower than it could).
The counter is a function-local **static** specifically so the delegate does not capture a stack variable
that an early return would leave dangling.

**D8b — Bar colour is the brand purple `#5B4593`,** track same hue at 0.22 alpha so it reads as one
component. The render target is `DXGI_FORMAT_B8G8R8A8_UNORM` (not `_SRGB`), so `D2D1::ColorF` values are
written through unconverted and the on-screen result is exactly the authored hex — no gamma surprise.
Both values are named constants in one place.

Animation requires continuous repaint, which arrives as a `WM_TIMER` on the splash thread — the same
property that makes the whole design work, since it keeps ticking while the game thread is blocked. Two
consequences handled: text layouts are now **cached** and rebuilt only when their string changes (four
`CreateTextLayout` calls per frame would be waste on a machine already compiling shaders), and the timer is
killed on `WM_DESTROY`.

## Consequences

- **Zero files under `Engine/Source/Runtime/**` are touched, now or on any future change to splash
  typography, layout, or status text.** That is the entire point of this ADR and the reason the interim
  engine patch was reverted rather than extended.
- We inherit responsibility for progress text. The engine's automatic `FeedbackContextEditor` feed is gone.
  This is a net gain — meaningful Theatre-stage messages instead of Epic slow-task strings — but it is
  instrumentation that must be written (D2's corollary rule applies).
- One new dependency surface: D2D/WIC/DWrite COM on a pre-engine worker thread. Precedent exists in this
  codebase — the stock splash already uses WIC (COM) the same way.
- The hidden `HWND_MESSAGE` Z-order guard window must be replicated (`WindowsPlatformSplash.cpp` ~830-845,
  ~897-901). Without it, destroying the splash sends the main window behind other applications.
- Not a one-way door. The feature is one translation unit in a module we own; deleting it and dropping
  `-NOSPLASH` restores stock behavior exactly.

## Alternatives rejected

- **Patch `WindowsPlatformSplash.cpp` (the reverted approach).** Re-apply-forever engine debt that a resync
  silently reverts, and it still could not deliver centering or 0.2px tracking. Strictly dominated.
- **`FPreLoadScreenManager`.** The supported route, and unusable here — hard-gated on `!GIsEditor`
  (Verification 2), failing silently.
- **Bake all type into the PNG and keep the stock splash.** Genuinely zero-cost and satisfies the *typography*
  spec exactly; explicitly considered and offered to the lead. Rejected only because it cannot show a live
  status line, and the cold-boot window is long enough that a static image reads as a hang. Note this remains
  the correct answer for every *static* line — see D3's scope, which uses live text only where it must.
- **Suppress with no replacement window.** Leaves tens of seconds of no feedback at all. Worse than stock.
- **Slate-based early screen.** Blocked by the same thread that the splash exists to cover (D2).
