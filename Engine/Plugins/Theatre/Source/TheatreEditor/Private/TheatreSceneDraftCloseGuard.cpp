// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSceneDraftCloseGuard.h"

#include "Editor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Systems/TheatreTimeline.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/STheatreConfirmDialog.h"

#define LOCTEXT_NAMESPACE "TheatreSceneDraftCloseGuard"

bool FTheatreSceneDraftCloseGuard::CanCloseApp()
{
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!TSS || !TSS->HasSceneDraft())
	{
		return true;
	}

	const int32 Edits = TSS->GetSceneDraftEditCount();
	const ETheatreConfirmChoice Choice = STheatreConfirmDialog::AskChoice(
		LOCTEXT("WindowTitle", "Unapplied Scene Edits"),
		FText::Format(LOCTEXT("Title", "Apply {0} unapplied scene {0}|plural(one=edit,other=edits) before closing?"), Edits),
		LOCTEXT("Message", "Apply writes them to the shot files and the clip playlist (the scene reloads first, about 30 s), then Theatre closes. Discard closes without them; nothing on disk changes."),
		LOCTEXT("Apply", "Apply and Close"),
		/*bDestructive*/ false,
		LOCTEXT("Discard", "Discard and Close"),
		/*bSecondaryDestructive*/ true);

	if (Choice == ETheatreConfirmChoice::Secondary)
	{
		TSS->DiscardSceneDraft();
		return true;
	}
	if (Choice != ETheatreConfirmChoice::Confirm)
	{
		return false;
	}

	FText Error;
	if (TSS->ApplySceneDraft(&Error))
	{
		return true;
	}
	// Part of the draft is still pending: stay open so it isn't lost.
	FNotificationInfo Info(FText::Format(LOCTEXT("ApplyFailed", "Some scene edits were not applied, so Theatre stayed open: {0}"), Error));
	Info.ExpireDuration = 10.f;
	Info.bUseSuccessFailIcons = true;
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
