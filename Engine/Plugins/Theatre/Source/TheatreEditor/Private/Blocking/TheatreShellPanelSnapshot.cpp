// Copyright Mihira Visual Labs Pvt Ltd.

#include "Blocking/TheatreShellPanelSnapshot.h"

#include "ITheatreViewportService.h"

namespace
{
	const FName ShellOutlinerPanelId(TEXT("TheatreOutliner"));
	const FName ShellTimelinePanelId(TEXT("TheatreTimeline"));
	const FName ShellAssetLibraryPanelId(TEXT("TheatreAssetLibrary"));
}

FName FTheatreShellPanelSnapshot::GetBottomDockId(bool bTimelinePanelRegistered)
{
	return bTimelinePanelRegistered ? ShellTimelinePanelId : ShellAssetLibraryPanelId;
}

void FTheatreShellPanelSnapshot::CaptureAndHide(ITheatreViewportService& ViewportService, bool bTimelinePanelRegistered)
{
	CapturedBottomDockId = GetBottomDockId(bTimelinePanelRegistered);
	bOutlinerWasOpen = ViewportService.IsDockPanelOpen(ShellOutlinerPanelId);
	bBottomDockWasOpen = ViewportService.IsDockPanelOpen(CapturedBottomDockId);

	ViewportService.SetDockPanelOpen(ShellOutlinerPanelId, false);
	ViewportService.SetDockPanelOpen(CapturedBottomDockId, false);

	bValid = true;
}

void FTheatreShellPanelSnapshot::Restore(ITheatreViewportService& ViewportService, bool bTimelinePanelRegistered, bool bSkipBottomDockIfSwitched)
{
	if (!bValid)
	{
		return;
	}

	ViewportService.SetDockPanelOpen(ShellOutlinerPanelId, bOutlinerWasOpen);

	const FName BottomDockIdNow = GetBottomDockId(bTimelinePanelRegistered);
	if (!(bSkipBottomDockIfSwitched && BottomDockIdNow != CapturedBottomDockId))
	{
		ViewportService.SetDockPanelOpen(BottomDockIdNow, bBottomDockWasOpen);
	}

	bValid = false;
}
