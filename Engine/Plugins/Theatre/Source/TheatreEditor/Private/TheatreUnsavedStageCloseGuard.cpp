// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreUnsavedStageCloseGuard.h"

#include "Framework/Notifications/NotificationManager.h"
#include "Misc/Paths.h"
#include "Sync/TheatreSyncAccess.h"
#include "TheatreStatics.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/STheatreConfirmDialog.h"

#define LOCTEXT_NAMESPACE "TheatreUnsavedStageCloseGuard"

namespace TheatreUnsavedStageCloseGuardPrivate
{
	/** The stage's name as the user knows it: the opened root layer's file name, else "the stage". */
	FText StageDisplayName(const AUsdStageActor& StageActor)
	{
		const FString Base = FPaths::GetBaseFilename(StageActor.RootLayer.FilePath);
		return Base.IsEmpty() ? LOCTEXT("TheStage", "the stage") : FText::FromString(Base);
	}

	void NotifySaveFailed()
	{
		FNotificationInfo Info(LOCTEXT("SaveFailed",
			"The stage still has unsaved changes after saving, so Theatre stayed open. See the Output Log, then save again or close without saving."));
		Info.ExpireDuration = 10.f;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}
}

FTheatreUnsavedStageCloseGuard::FTheatreUnsavedStageCloseGuard(TFunction<AUsdStageActor*()> InResolveStageActor, TFunction<bool()> InIsSceneView)
	: ResolveStageActor(MoveTemp(InResolveStageActor))
	, IsSceneView(MoveTemp(InIsSceneView))
{
}

bool FTheatreUnsavedStageCloseGuard::CanCloseApp()
{
	using namespace TheatreUnsavedStageCloseGuardPrivate;

	AUsdStageActor* StageActor = ResolveStageActor ? ResolveStageActor() : nullptr;
	if (!StageActor)
	{
		return true;
	}
	// Where SaveStage refuses (lead 2026-11-05: the scene view saves nothing; a read-only stage: newer format or show
	// sync), offering Save would be a button that does nothing. Same gates as autosave.
	if ((IsSceneView && IsSceneView()) || TheatreSync::IsStageReadOnly(StageActor))
	{
		return true;
	}
	if (!UTheatreStatics::HasUnsavedStageChanges(StageActor))
	{
		return true;
	}

	const ETheatreConfirmChoice Choice = STheatreConfirmDialog::AskChoice(
		LOCTEXT("WindowTitle", "Unsaved Changes"),
		FText::Format(LOCTEXT("Title", "Save changes to {0} before closing?"), StageDisplayName(*StageActor)),
		LOCTEXT("Message", "The stage has edits that are not saved yet. Close Without Saving loses them; the files on disk stay as they were at the last save."),
		LOCTEXT("Save", "Save and Close"),
		/*bDestructive*/ false,
		LOCTEXT("Discard", "Close Without Saving"),
		/*bSecondaryDestructive*/ true);

	if (Choice == ETheatreConfirmChoice::Secondary)
	{
		UE_LOG(LogTemp, Display, TEXT("[close] closing without saving the stage's unsaved changes (user's choice)"));
		return true;
	}
	if (Choice != ETheatreConfirmChoice::Confirm)
	{
		return false;
	}

	UTheatreStatics::SaveStage(StageActor);
	// SaveStage returns nothing; the dirty test is the proof. Still dirty = something was not written: stay open.
	if (UTheatreStatics::HasUnsavedStageChanges(StageActor))
	{
		UE_LOG(LogTemp, Warning, TEXT("[close] save before close left the stage dirty; staying open"));
		NotifySaveFailed();
		return false;
	}
	UE_LOG(LogTemp, Display, TEXT("[close] saved the stage before closing"));
	return true;
}

#undef LOCTEXT_NAMESPACE
