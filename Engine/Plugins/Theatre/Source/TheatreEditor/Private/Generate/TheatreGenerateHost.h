// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// Generate It tab host (doc 140 section 3 = doc 139 section 12.4). Replaces the one-SWindow-per-asset registry.
//   - ONE nomad dock tab ("Generate It", TheatreGenerateHost) with its own tab manager; inside it one document SDockTab
//     per asset key, each hosting an STheatreGenerateTab (the old window's content).
//   - ONE shared preview viewport (one FAdvancedPreviewScene): the foreground document tab claims it on tick (only the
//     foreground tab of a stack ticks) and shows its selected version (ShowLayer).
//   - Open(): the library's "Generate It" and the dressing panel's Open button - opens or focuses the asset's tab.
//   - OpenInBackground(): a build finished (or a restore after reopening a sequence) - the tab appears, but never while
//     the user is busy (typing, dragging, a modal, input in the last 2 s): it waits until they are idle.
// Closing a tab no longer stops its build: the build belongs to UTheatreGenerateBuildService.
// =====================================================================================

#include "CoreMinimal.h"

struct FTheatreAsset;
struct FTheatreGenerateTarget;
class SBox;
class STheatreGenerateTab;
class STheatreGeneratePreviewViewport;

namespace TheatreGenerateHost
{
	/** Register the host's nomad tab spawner and fill FTheatreGenerateWindowHooks. FTheatreEditorModule Startup / Shutdown. */
	void Startup();
	void Shutdown();

	/** Open (or focus) the tab for Target. */
	void Open(const FTheatreGenerateTarget& Target);
	void OpenAsset(const FTheatreAsset& Asset);

	/** Open the tab for Target without taking focus from a busy user (deferred until idle; never focused over typing). */
	void OpenInBackground(const FTheatreGenerateTarget& Target);

	/** The busy rule above (Slate state only). */
	bool IsUserBusy();

	/** The shared viewport when Tab holds it, else null. */
	TSharedPtr<STheatreGeneratePreviewViewport> GetViewportFor(const STheatreGenerateTab* Tab);

	/** Tab is in the foreground: move the shared viewport into Slot. True when it moved (the tab then shows its version). */
	bool ClaimViewport(const TSharedRef<STheatreGenerateTab>& Tab, const TSharedRef<SBox>& Slot);
}
