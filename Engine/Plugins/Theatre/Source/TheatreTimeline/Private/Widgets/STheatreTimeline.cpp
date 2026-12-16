// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#include "Widgets/STheatreTimeline.h"

#include "FTheatreAppStyle.h"
#include "ITheatreMocapLauncher.h"
#include "ITheatreRenderLauncher.h"
#include "ITheatreViewportService.h"
#include "SSimpleButton.h"
#include "TheatreCameraConsoleModule.h"
#include "Systems/TheatrePrevizImport.h"
#include "Systems/TheatreTimeline.h"
#include "Systems/TheatreTimelineTransportHelpers.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "Widgets/STheatreBreadcrumb.h"
#include "Widgets/STheatreConfirmDialog.h"
#include "Widgets/STheatreDetailTooltip.h"
#include "Widgets/SSceneDraftNotice.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreRenderMenu.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/IMenu.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Widgets/STimeSlider.h"
#include "Widgets/STimelineOutliner.h"
#include "Widgets/STimelineSceneOutliner.h"
#include "Widgets/STimelineTrackArea.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "TheatreStatics.h"
#include "USDStageActor.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

void STheatreTimeline::Construct(const FArguments& InArgs)
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->OnShotLoaded.AddSP(this, &STheatreTimeline::OpenShot);
		TSS->PrimSelectionChanged.AddSP(this, &STheatreTimeline::PrimSelectionChanged);
	}

	BuildWidget();
}

STheatreTimeline::~STheatreTimeline()
{
	ITheatreViewportService* ViewportService = SceneDraftNotice.IsValid() ? GetTheatreViewportService() : nullptr;
	if (ViewportService)
	{
		ViewportService->RemoveViewportOverlay(SceneDraftNotice.ToSharedRef());
	}
}

void STheatreTimeline::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Re-query the bus rather than cache it (see ITheatreViewportService); it is absent outside Theatre.exe.
	if (!SceneDraftNotice.IsValid())
	{
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			SceneDraftNotice = SNew(SSceneDraftNotice);
			ViewportService->AddViewportOverlay(SceneDraftNotice.ToSharedRef());
		}
	}
}

FText STheatreTimeline::GetTimeText() const
{
	return FText::FromString("00:00:00 | 00:00:00");
}

TOptional<int> STheatreTimeline::GetPlaybackStartFrameNumber() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return TSS ? TSS->GetStartFrame().Value : 0;
}

TOptional<int> STheatreTimeline::GetPlaybackEndFrameNumber() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return TSS ? TSS->GetEndFrame().Value : 0;
}

FReply STheatreTimeline::FilterCameras()
{
	Outliner->SetFilter(EPrimFiltersType::Camera);
	
	return FReply::Handled();
}

FReply STheatreTimeline::FilterActors()
{
	Outliner->SetFilter(EPrimFiltersType::Actor);
	
	return FReply::Handled();
}

bool STheatreTimeline::ExitToSceneView()
{
	//Unload current shot
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS)
		return false;

	// Checked BEFORE ExitShot: it saves + flattens the shot's lay into its clip, which must never happen under a
	// running bake (the bake would then write the lay of a shot scene mode no longer reads).
	FText CannotLeaveReason;
	if (!TSS->CanLeaveCurrentShot(&CannotLeaveReason))
	{
		UE_LOG(LogTemp, Warning, TEXT("ExitToSceneView refused: %s"), *CannotLeaveReason.ToString());
		return false;
	}

	// Resolve the loaded stage actor up front: needed for the ExitShot
	// dispatch and for the EnterSceneMode call below.
	AUsdStageActor* StageActor = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		StageActor = *It;
		break;
	}
	const FString SceneStagePath = StageActor ? StageActor->RootLayer.FilePath : FString();

	// If we're currently inside a shot, dispatch ExitShot before unloading
	// so the shot's edits get saved + flattened + clip-upserted on the way
	// out. ExitShot replaces the old UpdateMasterClips full-rebuild path.
	if (UTheatreShots* CurrentShot = TSS->GetCurrentShot())
	{
		if (!SceneStagePath.IsEmpty())
		{
			// The ExitShot arguments are worked out in ONE place, shared with the stage-change / shutdown path.
			FString ExitError;
			if (!TSS->ExitCurrentShot(SceneStagePath, &ExitError))
			{
				// Stay in the shot. exit_shot is not atomic (it can die after dropping the lay sublayer or moving the
				// edit target), so re-enter to put the shot composition back; enter_shot is idempotent. Unloading
				// here instead is what left the stage half-exited and broke scene playback for every shot.
				UE_LOG(LogTemp, Error, TEXT("ExitToSceneView: exit_shot failed for %s - staying in the shot. %s"),
					*CurrentShot->ShotName.ToString(), *ExitError);
				UTheatreStatics::EnterShot(SceneStagePath, CurrentShot->ShotName.ToString());

				FNotificationInfo Info(FText::Format(
					NSLOCTEXT("TheatreTimeline", "ExitShotFailed", "Couldn't leave {0} - its clip was not saved. Still in the shot; see the Output Log."),
					FText::FromName(CurrentShot->ShotName)));
				Info.ExpireDuration = 8.f;
				Info.bUseSuccessFailIcons = true;
				if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
				{
					Item->SetCompletionState(SNotificationItem::CS_Fail);
				}
				return false;
			}
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("OnSceneButtonClicked: no stage actor / root layer; skipping ExitShot"));
		}
	}

	UTheatreShots* ExitedShot = TSS->GetCurrentShot();
	TSS->UnloadShot();

	if (!SceneStagePath.IsEmpty())
	{
		TSS->EnterSceneMode(SceneStagePath);

		// Land on the shot just left, not frame 0: cam_<scope> then shows that shot's camera, the one last looked
		// through. EnterSceneMode has just recomputed every shot's StartFrame.
		if (ExitedShot)
		{
			TSS->SetCurrentTime(ExitedShot->StartFrame);
		}
		// No cam_<scope> to follow (EnterSceneMode left the viewport unpossessed): look through the camera itself.
		if (!TSS->IsSceneCameraPossessed())
		{
			TSS->PilotLastShotCamera();
		}
	}

	bIsInShotMode = false;
	BuildWidget();
	return true;
}

FReply STheatreTimeline::OnSceneButtonClicked()
{
	UE_LOG(LogTemp, Warning, TEXT("[DEBUG] OnSceneButtonClicked: ENTER"));
	ExitToSceneView();
	return FReply::Handled();
}

FReply STheatreTimeline::OnRewindButtonClicked()
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->Rewind();
	}
	return FReply::Handled();
}

FReply STheatreTimeline::OnStopButtonClicked()
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->Stop();
	}
	return FReply::Handled();
}

FReply STheatreTimeline::OnPlayButtonClicked()
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		if (TSS->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			TSS->Pause();
		}
		else
		{
			TSS->Play();
		}
	}
	return FReply::Handled();
}

FReply STheatreTimeline::OnSaveButtonClicked()
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->SaveScene();
	}
	return FReply::Handled();
}

bool STheatreTimeline::CanRenderNow(FText& OutReason) const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !TSS->GetScene() || TSS->GetScene()->GetShots().IsEmpty())
	{
		OutReason = FText::FromString(TEXT("No scene with shots is open."));
		return false;
	}
	if (bIsInShotMode && !TSS->GetCurrentShot())
	{
		OutReason = FText::FromString(TEXT("No shot is loaded."));
		return false;
	}
	// Scene view: the render reads the saved clip playlist, which an unapplied scene draft doesn't match. In a shot:
	// a GenAnim bake running would be re-flattened under it (the same rule as leaving the shot).
	if (!TSS->CanLeaveCurrentShot(&OutReason))
	{
		return false;
	}

	ITheatreRenderLauncher* Launcher = ITheatreRenderLauncher::Get();
	if (!Launcher)
	{
		OutReason = FText::FromString(TEXT("Render is not available yet: no render launcher is registered."));
		return false;
	}
	return Launcher->CanRender(OutReason);
}

TSharedRef<SWidget> STheatreTimeline::MakeSceneDraftControls()
{
	return SNew(SHorizontalBox)
		.Visibility_Lambda([]()
		{
			const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
			return TSS && TSS->HasSceneDraft() ? EVisibility::Visible : EVisibility::Collapsed;
		})
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 10.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning")))
			.Text_Lambda([]()
			{
				const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
				const int32 Edits = TSS ? TSS->GetSceneDraftEditCount() : 0;
				return FText::Format(NSLOCTEXT("TheatreTimeline", "SceneDraftEdits", "{0} unapplied {0}|plural(one=edit,other=edits)"), Edits);
			})
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(STheatreIconButton)
			.Width(0.f)
			.Height(26.f)
			.CornerRadius(13.f)
			.bFlat(true)
			.IsFocusable(false)
			.Label(NSLOCTEXT("TheatreTimeline", "DiscardSceneDraft", "Discard"))
			.ToolTip(STheatreDetailTooltip::MakeText(NSLOCTEXT("TheatreTimeline", "DiscardSceneDraftToolTip", "Throw the scene edits away; the shots go back to how they were saved.")))
			.OnClicked(this, &STheatreTimeline::OnDiscardSceneDraftClicked)
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 10.f, 0.f)
		[
			SNew(STheatreIconButton)
			.Width(0.f)
			.Height(26.f)
			.CornerRadius(13.f)
			.IsFocusable(false)
			.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
			.Label(NSLOCTEXT("TheatreTimeline", "ApplySceneDraft", "Apply"))
			.ToolTip(STheatreDetailTooltip::MakeText(NSLOCTEXT("TheatreTimeline", "ApplySceneDraftToolTip", "Write the scene edits: shot files and assets, then the clip playlist once. The scene reloads (about 30 s).")))
			.OnClicked(this, &STheatreTimeline::OnApplySceneDraftClicked)
		];
}

FReply STheatreTimeline::OnApplySceneDraftClicked()
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	FText Error;
	if (TSS && !TSS->ApplySceneDraft(&Error))
	{
		FNotificationInfo Info(FText::Format(NSLOCTEXT("TheatreTimeline", "ApplySceneDraftFailed", "Some scene edits were not applied: {0}"), Error));
		Info.ExpireDuration = 10.f;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}
	return FReply::Handled();
}

FReply STheatreTimeline::OnDiscardSceneDraftClicked()
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !TSS->HasSceneDraft())
	{
		return FReply::Handled();
	}
	const int32 Edits = TSS->GetSceneDraftEditCount();
	if (STheatreConfirmDialog::Ask(
		NSLOCTEXT("TheatreTimeline", "DiscardSceneDraftWindowTitle", "Discard Scene Edits"),
		FText::Format(NSLOCTEXT("TheatreTimeline", "DiscardSceneDraftConfirmTitle", "Discard {0} unapplied {0}|plural(one=edit,other=edits)?"), Edits),
		NSLOCTEXT("TheatreTimeline", "DiscardSceneDraftConfirmMessage", "The shots go back to their saved order and lengths, and deleted shots come back. Nothing on disk changes."),
		NSLOCTEXT("TheatreTimeline", "DiscardSceneDraftConfirmButton", "Discard"),
		/*bDestructive*/ true))
	{
		TSS->DiscardSceneDraft();
	}
	return FReply::Handled();
}

FText STheatreTimeline::GetRenderButtonToolTip() const
{
	FText Reason;
	if (!CanRenderNow(Reason))
	{
		return Reason;
	}
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const UTheatreShots* Shot = bIsInShotMode && TSS ? TSS->GetCurrentShot() : nullptr;
	return Shot
		? FText::Format(NSLOCTEXT("TheatreTimeline", "RenderShotTip", "Render this shot ({0}): choose the format, passes and folder."), FText::FromName(Shot->ShotName))
		: NSLOCTEXT("TheatreTimeline", "RenderSceneTip", "Render all shots of this scene (one render per shot, over its clip window): choose the format, passes and folder.");
}

FReply STheatreTimeline::OnRenderButtonClicked()
{
	FText Reason;
	if (!CanRenderNow(Reason))
	{
		return FReply::Handled();
	}
	RenderMenuPosition = FSlateApplication::Get().GetCursorPos();
	OpenRenderMenu();
	return FReply::Handled();
}

TSharedPtr<FTheatreRenderRequest> STheatreTimeline::GetRenderSettings()
{
	if (!RenderSettings.IsValid())
	{
		RenderSettings = MakeShared<FTheatreRenderRequest>();
		// Remembered per project (EditorPerProjectUserSettings.ini), so the menu opens as last used.
		const TCHAR* Section = TEXT("Theatre.RenderMenu");
		FString Format;
		if (GConfig->GetString(Section, TEXT("Format"), Format, GEditorPerProjectIni))
		{
			RenderSettings->Format = Format == TEXT("png") ? ETheatreRenderImageFormat::Png : ETheatreRenderImageFormat::Exr;
		}
		int32 Passes = 0;
		if (GConfig->GetInt(Section, TEXT("Passes"), Passes, GEditorPerProjectIni))
		{
			RenderSettings->Passes = static_cast<ETheatreRenderPass>(Passes & static_cast<int32>(ETheatreRenderPass::All));
		}
		GConfig->GetString(Section, TEXT("OutputFolder"), RenderSettings->OutputFolder, GEditorPerProjectIni);
	}
	return RenderSettings;
}

void STheatreTimeline::SaveRenderSettings() const
{
	if (!RenderSettings.IsValid())
	{
		return;
	}
	const TCHAR* Section = TEXT("Theatre.RenderMenu");
	GConfig->SetString(Section, TEXT("Format"), RenderSettings->Format == ETheatreRenderImageFormat::Png ? TEXT("png") : TEXT("exr"), GEditorPerProjectIni);
	GConfig->SetInt(Section, TEXT("Passes"), static_cast<int32>(RenderSettings->Passes), GEditorPerProjectIni);
	GConfig->SetString(Section, TEXT("OutputFolder"), *RenderSettings->OutputFolder, GEditorPerProjectIni);
	GConfig->Flush(/*bRemoveFromCache*/ false, GEditorPerProjectIni);
}

void STheatreTimeline::OpenRenderMenu()
{
	ITheatreRenderLauncher* Launcher = ITheatreRenderLauncher::Get();
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!Launcher || !TSS || !TSS->GetScene())
	{
		return;
	}
	const UTheatreShots* Shot = bIsInShotMode ? TSS->GetCurrentShot() : nullptr;
	const int32 NumShots = TSS->GetScene()->GetShots().Num();
	const FText Title = Shot
		? FText::Format(NSLOCTEXT("TheatreTimeline", "RenderMenuShotTitle", "Render shot {0}"), FText::FromName(Shot->ShotName))
		: FText::Format(NSLOCTEXT("TheatreTimeline", "RenderMenuSceneTitle", "Render all {0} {0}|plural(one=shot,other=shots)"), NumShots);
	const FText Subtitle = Shot
		? NSLOCTEXT("TheatreTimeline", "RenderMenuShotSub", "Only this shot, as it is now: its edits are saved first.")
		: NSLOCTEXT("TheatreTimeline", "RenderMenuSceneSub", "Every shot of the scene, one after another, each over its own frames.");

	TSharedRef<STheatreRenderMenu> Menu = SNew(STheatreRenderMenu)
		.Settings(GetRenderSettings())
		.DefaultFolder(Launcher->GetDefaultOutputFolder())
		.Title(Title)
		.Subtitle(Subtitle)
		.OnSettingsChanged(FSimpleDelegate::CreateSP(this, &STheatreTimeline::SaveRenderSettings))
		.OnBrowseFolder(FSimpleDelegate::CreateSP(this, &STheatreTimeline::BrowseRenderFolder))
		.OnRender(FSimpleDelegate::CreateSP(this, &STheatreTimeline::StartRender));

	// Above the timeline, never over it: the card's bottom edge sits a small gap above the timeline's top edge, and its
	// right edge touches the timeline's right edge (lead, 2026-12-04). Measured before it is shown.
	const FGeometry& Geometry = GetTickSpaceGeometry();
	const float Scale = Geometry.Scale;
	Menu->SlatePrepass(Scale);
	const FVector2D MenuSize = FVector2D(Menu->GetDesiredSize()) * Scale;
	const FVector2D TimelineTopLeft = FVector2D(Geometry.GetAbsolutePosition());
	const double TimelineRight = TimelineTopLeft.X + Geometry.GetAbsoluteSize().X;
	constexpr double GapAbove = 8.0;
	const FVector2D Position(TimelineRight - MenuSize.X, TimelineTopLeft.Y - MenuSize.Y - GapAbove * Scale);

	RenderMenu = FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), Menu, Position,
		FPopupTransitionEffect(FPopupTransitionEffect::None));
}

void STheatreTimeline::BrowseRenderFolder()
{
	// The OS dialog takes focus, which dismisses the menu: close it first, then open it again with the new folder.
	if (TSharedPtr<IMenu> Open = RenderMenu.Pin())
	{
		Open->Dismiss();
	}
	TSharedPtr<FTheatreRenderRequest> Settings = GetRenderSettings();
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	const ITheatreRenderLauncher* Launcher = ITheatreRenderLauncher::Get();
	FString Default = Launcher ? Launcher->GetDefaultOutputFolder() : FString();
	FPaths::NormalizeDirectoryName(Default);
	if (DesktopPlatform)
	{
		const TSharedPtr<SWindow> Parent = FSlateApplication::Get().FindWidgetWindow(AsShared());
		const void* ParentHandle = Parent.IsValid() && Parent->GetNativeWindow().IsValid() ? Parent->GetNativeWindow()->GetOSWindowHandle() : nullptr;
		const FString Start = !Settings->OutputFolder.IsEmpty() ? Settings->OutputFolder : Default;
		FString Chosen;
		if (DesktopPlatform->OpenDirectoryDialog(ParentHandle, TEXT("Render to folder"), Start, Chosen))
		{
			FPaths::NormalizeDirectoryName(Chosen);
			Settings->OutputFolder = Chosen.Equals(Default, ESearchCase::IgnoreCase) ? FString() : Chosen;
			SaveRenderSettings();
		}
	}
	FText Reason;
	if (CanRenderNow(Reason))
	{
		OpenRenderMenu();
	}
}

void STheatreTimeline::StartRender()
{
	if (TSharedPtr<IMenu> Open = RenderMenu.Pin())
	{
		Open->Dismiss();
	}
	FText Reason;
	if (!CanRenderNow(Reason))	// re-checked: things may have changed while the menu was open
	{
		return;
	}
	const TSharedPtr<FTheatreRenderRequest> Settings = GetRenderSettings();
	if (!EnumHasAnyFlags(Settings->Passes, ETheatreRenderPass::All))
	{
		return;	// the menu keeps Render disabled while no pass is ticked
	}

	// CanRenderNow guarantees the subsystem, a scene with shots, and a launcher.
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const UTheatreScene* Scene = TSS->GetScene();
	TArray<FName> ShotNames;
	if (const UTheatreShots* Shot = bIsInShotMode ? TSS->GetCurrentShot() : nullptr)
	{
		// Inside a shot: just this shot, re-flattened first so the render sees the shot as it is now.
		FString Error;
		if (!TSS->RefreshCurrentShotClip(&Error))
		{
			FNotificationInfo Info(FText::Format(NSLOCTEXT("TheatreTimeline", "RenderShotRefreshFailed", "Render not started: could not update the shot's clip. {0}"),
				FText::FromString(Error)));
			Info.ExpireDuration = 10.f;
			Info.bUseSuccessFailIcons = true;
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(SNotificationItem::CS_Fail);
			}
			return;
		}
		ShotNames.Add(Shot->ShotName);
	}
	else
	{
		for (const TObjectPtr<UTheatreShots>& SceneShot : Scene->GetShots())
		{
			if (SceneShot)
			{
				ShotNames.Add(SceneShot->ShotName);
			}
		}
	}
	ITheatreRenderLauncher::Get()->RequestRender(*Scene, ShotNames, *Settings);
}

bool STheatreTimeline::CanSolveMocapNow(FText& OutReason) const
{
	if (!bIsInShotMode)
	{
		OutReason = FText::FromString(TEXT("Open a shot to solve mocap: the take is written into that shot."));
		return false;
	}
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !TSS->GetCurrentShot())
	{
		OutReason = FText::FromString(TEXT("No shot is open."));
		return false;
	}
	ITheatreMocapLauncher* Launcher = ITheatreMocapLauncher::Get();
	if (!Launcher)
	{
		OutReason = FText::FromString(TEXT("Solve Mocap is not available: no mocap launcher is registered."));
		return false;
	}
	return Launcher->CanSolve(OutReason);
}

FText STheatreTimeline::GetSolveMocapButtonToolTip() const
{
	FText Reason;
	return CanSolveMocapNow(Reason)
		? FText::FromString(TEXT("Solve a video of one or two performers for this shot. Not tied to a character: you pick which character gets each performer in Review."))
		: Reason;
}

FReply STheatreTimeline::OnSolveMocapButtonClicked()
{
	FText Reason;
	if (!CanSolveMocapNow(Reason))
	{
		return FReply::Handled();
	}
	// CanSolveMocapNow guarantees the subsystem, a current shot and a launcher.
	ITheatreMocapLauncher::Get()->OpenSolveMocap(*GEditor->GetEditorSubsystem<UTheatreTimeline>()->GetCurrentShot());
	return FReply::Handled();
}

bool STheatreTimeline::CanImportPrevizNow(FText& OutReason) const
{
	TheatrePrevizImport::EImportKind Kind = TheatrePrevizImport::EImportKind::Full;
	return TheatrePrevizImport::CanImportNow(Kind, OutReason);
}

FText STheatreTimeline::GetImportPrevizToolTip() const
{
	TheatrePrevizImport::EImportKind Kind = TheatrePrevizImport::EImportKind::Full;
	FText Reason;
	if (!TheatrePrevizImport::CanImportNow(Kind, Reason))
	{
		return Reason;
	}
	return Kind == TheatrePrevizImport::EImportKind::Full
		? NSLOCTEXT("TheatreTimeline", "PrevizImportTip", "Import Previz\nBuild this scene from a Blender previz export: its shots, cameras, set, props and animation.")
		: NSLOCTEXT("TheatreTimeline", "PrevizAnimTip", "Import Previz\nBring a later Blender export's animation in as new takes. Shots, cameras and what is already placed stay as they are; anything the scene lacks is placed.");
}

FReply STheatreTimeline::OnImportPrevizClicked()
{
	TheatrePrevizImport::EImportKind Kind = TheatrePrevizImport::EImportKind::Full;
	FText Reason;
	if (PrevizMenuAnchor.IsValid() && TheatrePrevizImport::CanImportNow(Kind, Reason))
	{
		PrevizMenuAnchor->SetIsOpen(!PrevizMenuAnchor->IsOpen());
	}
	return FReply::Handled();
}

namespace PrevizMenuStyle
{
	// The main toolbar's settings-menu numbers (STheatreViewportToolbar's ViewportToolbarStyles), so the two read alike.
	constexpr float IconSize = 17.f;
	constexpr float IconGap = 10.f;
	constexpr float RowPaddingX = 10.f;
	constexpr float RowPaddingY = 6.f;
	constexpr float RowGap = 1.5f;
	constexpr float CardPadding = 8.f;
	constexpr float RowRadius = 8.f;
	constexpr float GapToButton = 8.f;
	constexpr float Width = 340.f;
}

TSharedRef<SWidget> STheatreTimeline::MakePrevizMenuRow(FName Icon, const FText& Label, const FText& Detail, const FText& ToolTip,
	bool bEnabled, TFunction<void()> OnClicked, bool bDestructive)
{
	const FLinearColor Text = FTheatreAppStyle::Get().GetColor(bDestructive ? "Theatre.Colours.Destructive" : bEnabled
		? "Theatre.Colours.TextPrimary" : "Theatre.Colours.TextMuted");
	return SNew(SButton)
		.ButtonStyle(&PrevizMenuRowStyle)
		.ContentPadding(FMargin(PrevizMenuStyle::RowPaddingX, PrevizMenuStyle::RowPaddingY))
		.IsFocusable(false)
		.IsEnabled(bEnabled)
		.ToolTipText(ToolTip)
		.OnClicked_Lambda([this, OnClicked]()
		{
			if (PrevizMenuAnchor.IsValid())
			{
				PrevizMenuAnchor->SetIsOpen(false);
			}
			if (OnClicked)
			{
				OnClicked();
			}
			return FReply::Handled();
		})
		.Content()
		[
			SNew(SHorizontalBox)
			// Fixed-width gutter: every label starts at the same x whatever the icon is.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, PrevizMenuStyle::IconGap, 0.f))
			[
				SNew(SBox)
				.WidthOverride(PrevizMenuStyle::IconSize)
				.HeightOverride(PrevizMenuStyle::IconSize)
				[
					SNew(SImage)
					.Image(Icon.IsNone() ? FStyleDefaults::GetNoBrush() : FTheatreAppStyle::Get().GetBrush(Icon))
					.ColorAndOpacity(FSlateColor(Text))
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(Text))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(12.f, 0.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(Detail)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
		];
}

TSharedRef<SWidget> STheatreTimeline::MakePrevizMenuContent()
{
	using namespace TheatrePrevizImport;
	PrevizMenuRowStyle = FTheatreAppStyle::MakeFlatButtonStyle(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"),
		PrevizMenuStyle::RowRadius);

	EImportKind Kind = EImportKind::Full;
	FText Reason;
	CanImportNow(Kind, Reason);
	const FString Scene = OpenSceneName();
	const FTimespan LocalOffset = FDateTime::Now() - FDateTime::UtcNow();
	TArray<FPackInfo> Mine, Others;
	for (const FPackInfo& P : ListPacks())
	{
		(P.Scope.Equals(Scene, ESearchCase::IgnoreCase) ? Mine : Others).Add(P);
	}

	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	auto Heading = [&List](const FText& Text, bool bFirst)
	{
		List->AddSlot()
			.AutoHeight()
			.Padding(FMargin(PrevizMenuStyle::RowPaddingX, bFirst ? 2.f : 10.f, PrevizMenuStyle::RowPaddingX, 4.f))
			[
				SNew(STextBlock)
				.Text(Text)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			];
	};
	auto Row = [&List](const TSharedRef<SWidget>& W)
	{
		List->AddSlot().AutoHeight().Padding(FMargin(0.f, PrevizMenuStyle::RowGap))[W];
	};
	auto PackRow = [this, &Row, LocalOffset](const FPackInfo& P)
	{
		const bool bOk = P.Problem.IsEmpty();
		const FText When = FText::FromString(P.CreatedUtc == FDateTime::MinValue() ? P.Name
			: (P.CreatedUtc + LocalOffset).ToString(TEXT("%d %b %Y, %H:%M")));
		const FText Detail = FText::FromString(bOk ? FString::Printf(TEXT("%s  \u00B7  %d shots"), *P.Scope, P.NumShots) : P.Problem);
		const FString Dir = P.Dir;
		Row(MakePrevizMenuRow("Theatre.Icons.PrevizImport", When, Detail, FText::FromString(P.Dir), bOk,
			[this, Dir]() { ImportPrevizPack(Dir); }));
	};

	Heading(Kind == EImportKind::Full
		? FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizSecFull", "Build {0} from a Blender export"), FText::FromString(Scene))
		: FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizSecAnim", "Bring a Blender export into {0}"), FText::FromString(Scene)), true);
	if (PacksDir().IsEmpty())
	{
		Row(MakePrevizMenuRow(NAME_None, NSLOCTEXT("TheatreTimeline", "PrevizNoDir", "No export folder"),
			NSLOCTEXT("TheatreTimeline", "PrevizNoDirDetail", "Root Path / project not set"), FText::GetEmpty(), false, nullptr));
	}
	else if (Mine.Num() == 0)
	{
		Row(MakePrevizMenuRow(NAME_None, FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizNone", "No exports for {0} yet"),
			FText::FromString(Scene)), FText::GetEmpty(), FText::FromString(PacksDir()), false, nullptr));
	}
	for (const FPackInfo& P : Mine)
	{
		PackRow(P);
	}
	if (Others.Num() > 0)
	{
		Heading(NSLOCTEXT("TheatreTimeline", "PrevizOthersHeading", "Other scenes' exports"), false);
		for (int32 i = 0; i < FMath::Min(Others.Num(), 5); ++i)
		{
			PackRow(Others[i]);
		}
		if (Others.Num() > 5)
		{
			Row(MakePrevizMenuRow(NAME_None, FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizOthersMore", "{0} more: use Browse"),
				Others.Num() - 5), FText::GetEmpty(), FText::GetEmpty(), false, nullptr));
		}
	}

	List->AddSlot()
		.AutoHeight()
		.Padding(FMargin(PrevizMenuStyle::RowPaddingX, 8.f))
		[
			SNew(SSeparator)
			.Thickness(1.f)
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted").CopyWithNewOpacity(0.35f)))
		];
	Row(MakePrevizMenuRow("Theatre.Icons.FolderOpen", NSLOCTEXT("TheatreTimeline", "PrevizBrowse", "Browse for an export folder..."),
		FText::GetEmpty(), NSLOCTEXT("TheatreTimeline", "PrevizBrowseTip", "An export folder somewhere else (one with a manifest.json)."),
		true, [this]() { BrowsePrevizPack(); }));

	// Old exports pile up (~0.4 GB each on gen63): keep each scene's newest 2. They can be made again from the .blend,
	// and an import copies what it uses, so this only frees disk.
	const FPrunePlan Prune = PlanPrune(2);
	if (Prune.Remove.Num() > 0)
	{
		FNumberFormattingOptions OneDecimal;
		OneDecimal.SetMaximumFractionalDigits(1);
		Row(MakePrevizMenuRow("Theatre.Icons.Delete",
			FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizPrune", "Delete {0} old {0}|plural(one=export,other=exports)..."), Prune.Remove.Num()),
			FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizPruneSize", "{0} GB"), FText::AsNumber(Prune.Bytes / 1073741824.0, &OneDecimal)),
			NSLOCTEXT("TheatreTimeline", "PrevizPruneTip", "Keeps each scene's newest 2 exports. An export can always be made again from the .blend; scenes already imported don't use them."),
			true, [Prune]()
			{
				TArray<FString> Names;
				for (const FPackInfo& P : Prune.Remove)
				{
					Names.Add(P.Name);
				}
				if (!STheatreConfirmDialog::Ask(NSLOCTEXT("TheatreTimeline", "PrevizPruneWindow", "Delete old exports"),
					NSLOCTEXT("TheatreTimeline", "PrevizPruneTitle", "Delete old previz exports?"),
					FText::FromString(FString::Printf(TEXT("These are deleted for good (%.1f GB); each scene keeps its newest 2:\n\n%s"),
						Prune.Bytes / 1073741824.0, *FString::Join(Names, TEXT("\n")))),
					NSLOCTEXT("TheatreTimeline", "PrevizPruneDo", "Delete"), true))
				{
					return;
				}
				FString Report;
				const int32 Done = TheatrePrevizImport::Prune(Prune, Report);
				FNotificationInfo Info(FText::FromString(TEXT("Old previz exports: ") + Report));
				Info.ExpireDuration = 8.f;
				if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
				{
					Item->SetCompletionState(Done == Prune.Remove.Num() ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
				}
			}, true));
	}

	// The gap sits OUTSIDE the card, so the card floats clear of the button (the toolbar menu's MenuTopGap).
	return SNew(SBox)
		.Padding(FMargin(0.f, 0.f, 0.f, PrevizMenuStyle::GapToButton))
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
			.Padding(FMargin(PrevizMenuStyle::CardPadding))
			[
				SNew(SBox)
				.WidthOverride(PrevizMenuStyle::Width)
				[
					List
				]
			]
		];
}

void STheatreTimeline::BrowsePrevizPack()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return;
	}
	const TSharedPtr<SWindow> Parent = FSlateApplication::Get().FindWidgetWindow(AsShared());
	const void* ParentHandle = Parent.IsValid() && Parent->GetNativeWindow().IsValid() ? Parent->GetNativeWindow()->GetOSWindowHandle() : nullptr;
	FString Chosen;
	if (DesktopPlatform->OpenDirectoryDialog(ParentHandle, TEXT("Previz export folder"), TheatrePrevizImport::PacksDir(), Chosen))
	{
		ImportPrevizPack(Chosen);
	}
}

void STheatreTimeline::ImportPrevizPack(FString PackDir)
{
	using namespace TheatrePrevizImport;
	EImportKind Kind = EImportKind::Full;
	FText Reason;
	if (!CanImportNow(Kind, Reason))	// re-checked: things may have changed while the menu was open
	{
		return;
	}
	const FPackInfo P = ReadPackInfo(PackDir);
	if (!P.Problem.IsEmpty())
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizBadPack", "{0} can't be imported: {1}."),
			FText::FromString(P.Dir), FText::FromString(P.Problem)));
		return;
	}
	const FString Scene = OpenSceneName();
	const FText ScopeWarning = P.Scope.Equals(Scene, ESearchCase::IgnoreCase) ? FText::GetEmpty()
		: FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizScopeWarn", "\n\nThis export was made for {0}, not {1}."), FText::FromString(P.Scope), FText::FromString(Scene));
	if (Kind == EImportKind::Animation)
	{
		// Two ways in (lead 2026-12-16): only what the scene lacks (nothing existing gets a take, so its active takes -
		// choreoGRAPH recordings - stay active), or every slot's animation as new, active takes.
		TArray<FString> Missing;
		FString Error;
		if (!ListMissingSlots(P.Dir, Missing, Error))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizMissingFailed",
				"Could not compare {0} with the scene: {1}"), FText::FromString(P.Name), FText::FromString(Error)));
			return;
		}
		const FText AllText = NSLOCTEXT("TheatreTimeline", "PrevizAllText",
			"All animation: every item gets this export's animation as a new take, and that take becomes the active one, "
			"also over choreoGRAPH takes (they stay in the take list).");
		const FText Title = FText::FromString(P.Name);
		const FText Window = NSLOCTEXT("TheatreTimeline", "PrevizWindow", "Import Previz");
		if (Missing.Num() == 0)
		{
			if (STheatreConfirmDialog::Ask(Window, Title, FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizNothingMissing",
				"{0} already has everything in this export.\n\n{1}{2}"), FText::FromString(Scene), AllText, ScopeWarning),
				NSLOCTEXT("TheatreTimeline", "PrevizDoAll", "All animation"), false))
			{
				RunAndNotify(Kind, P.Dir, false);
			}
			return;
		}
		FString Names;
		for (int32 i = 0; i < FMath::Min(Missing.Num(), 12); ++i)
		{
			Names += (i ? TEXT(", ") : TEXT("")) + Missing[i];
		}
		if (Missing.Num() > 12)
		{
			Names += FString::Printf(TEXT(" +%d more"), Missing.Num() - 12);
		}
		const ETheatreConfirmChoice Choice = STheatreConfirmDialog::AskChoice(Window, Title,
			FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizAskMissing",
				"{0} lacks {1} {1}|plural(one=item,other=items) from this export: {2}.\n\n"
				"Only what's missing: places them with their animation; nothing already in the scene changes.\n\n{3}{4}"),
				FText::FromString(Scene), Missing.Num(), FText::FromString(Names), AllText, ScopeWarning),
			FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizDoMissing", "Only what's missing ({0})"), Missing.Num()), false,
			NSLOCTEXT("TheatreTimeline", "PrevizDoAll", "All animation"), false);
		if (Choice != ETheatreConfirmChoice::Cancel)
		{
			RunAndNotify(Kind, P.Dir, Choice == ETheatreConfirmChoice::Confirm);
		}
		return;
	}
	const FText Message = FText::Format(NSLOCTEXT("TheatreTimeline", "PrevizAskFull",
		"Creates {0} shots in {1}, publishes the set and props, places them, and gives each shot its camera and animation.\n\n"
		"This can't be undone with Ctrl+Z. After it, shots and cameras are Theatre's: a later export brings only animation.{2}"),
		P.NumShots, FText::FromString(Scene), ScopeWarning);
	if (STheatreConfirmDialog::Ask(NSLOCTEXT("TheatreTimeline", "PrevizWindow", "Import Previz"), FText::FromString(P.Name), Message,
		NSLOCTEXT("TheatreTimeline", "PrevizDoFull", "Import"), false))
	{
		RunAndNotify(Kind, P.Dir);
	}
}

FReply STheatreTimeline::OnRefreshButtonClicked()
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{

	}
	return FReply::Handled();
}

FReply STheatreTimeline::OnHideClicked()
{
	// Re-query the bus every call and never cache it (see ITheatreViewportService): outside
	// Theatre.exe there is no chip dock and this degrades to a no-op. Id must stay in sync with
	// MakeTimelineDockDesc in TheatreEditor.cpp.
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetDockPanelOpen(FName(TEXT("TheatreTimeline")), false);
	}

	return FReply::Handled();
}

const FSlateBrush* STheatreTimeline::GetHeaderPlayPauseIcon() const
{
	return TheatreTimelineTransportHelpers::GetPlayPauseIcon(GEditor->GetEditorSubsystem<UTheatreTimeline>());
}

FText STheatreTimeline::GetActiveTakeLabel() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	UTheatreShots* Shot = TSS ? TSS->GetCurrentShot() : nullptr;
	const FString PrimPath = FTheatreCameraConsoleModule::Get().GetOpenConsoleCameraPrimPath();

	if (Shot && !PrimPath.IsEmpty())
	{
		if (UTheatreTakeBase* ActiveTake = Shot->GetActiveTakeForPrim(PrimPath))
		{
			return FText::FromName(ActiveTake->GetTakeName());
		}
	}
	return FText::FromString(TEXT("No Take"));
}

FReply STheatreTimeline::OnTakeBreadcrumbClicked()
{
	if (TakeBreadcrumbAnchor.IsValid())
	{
		TakeBreadcrumbAnchor->SetIsOpen(!TakeBreadcrumbAnchor->IsOpen());
	}
	return FReply::Handled();
}

TSharedRef<SWidget> STheatreTimeline::MakeTakesSheetContent()
{
	const FString PrimPath = FTheatreCameraConsoleModule::Get().GetOpenConsoleCameraPrimPath();
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	UTheatreShots* Shot = TSS ? TSS->GetCurrentShot() : nullptr;

	if (!Outliner.IsValid() || !Shot || PrimPath.IsEmpty())
	{
		return SNullWidget::NullWidget;
	}

	// UTheatreShots::FindTakesForPrim (which CreateTakeRowWidgets feeds straight to the SListView's
	// ListItemsSource) can return nullptr for a camera with no takes yet -- GetTakesForCamera
	// returns a plain TArray BY VALUE instead, safe to check here without risking that. A brand
	// new camera with zero takes is exactly the case this dropdown needs to explain rather than
	// just show blank: nothing to select or delete yet.
	const bool bHasTakes = Shot->GetTakesForCamera(PrimPath).Num() > 0;
	const TSharedRef<SWidget> Content = bHasTakes
		? Outliner->CreateTakeRowWidgets(PrimPath)
		: TSharedRef<SWidget>(SNew(SBox)
			.Padding(10.f)
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("No takes yet -- use Add Take on the camera bar")))
				.AutoWrapText(true)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]);

	// Reuses STimelineOutliner::CreateTakeRowWidgets directly -- every take row (SOutlinerTakeRow)
	// already supports select/activate and delete, nothing new needed here.
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(6.f)
		[
			SNew(SBox)
			.MinDesiredWidth(260.f)
			.MaxDesiredHeight(320.f)
			[
				Content
			]
		];
}

TSharedRef<SWidget> STheatreTimeline::MakePlaybackControlsWidget()
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();

	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString("Playback Range: "))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		]
		// Read-only: the range always follows the shots, and only a shot block's edge changes a shot's length.
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return FText::AsNumber(GetPlaybackStartFrameNumber().Get(0), &FNumberFormattingOptions::DefaultNoGrouping()); })
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(" : "))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return FText::AsNumber(GetPlaybackEndFrameNumber().Get(0), &FNumberFormattingOptions::DefaultNoGrouping()); })
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
		]
		;
}

FSlateColor STheatreTimeline::GetActorFilterBackgroundColour() const
{
	return Outliner && Outliner->GetFilter() == EPrimFiltersType::Actor ? FTheatreAppStyle::Get().GetColor(TEXT("Theatre.Colours.Accent")) : FColor(0,0,0,0);
}

FSlateColor STheatreTimeline::GetCameraFilterBackgroundColour() const
{
	return Outliner && Outliner->GetFilter() == EPrimFiltersType::Camera ? FTheatreAppStyle::Get().GetColor(TEXT("Theatre.Colours.Accent")) : FColor(0,0,0,0);
}

void STheatreTimeline::BuildWidget()
{
	float OutlinerWidthCoef = 0.3f, TrackAreaWidthCoef = 0.7f;
	TSharedRef<STimelineTrackArea> TrackArea = SNew(STimelineTrackArea);
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	TSS->LoadScene();

	if (bIsInShotMode)
	{
		ChildSlot
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.Padding(0)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
				[
					SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STheatreHeader)
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Timeline"))
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
					.Title(FText::FromString(TEXT("Timeline")))
					.LeftExtra()
					[
						SNew(SHorizontalBox)
						// Play/Pause + Stop, leftmost -- next to the "Timeline" label, shown only while
						// the Camera Console is open: the standalone Media Panel overlay is hidden for
						// that duration (FTheatreEditorModule's own console-open panel coordination), so
						// this is otherwise the only way to control playback from here. Reuses the SAME
						// button handlers the (currently unwired-in-header) OnPlayButtonClicked/
						// OnStopButtonClicked already provide.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(0.f, 0.f, 12.f, 0.f)
						[
							SNew(SBox)
							.Visibility_Lambda([]()
							{
								return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() ? EVisibility::Visible : EVisibility::Collapsed;
							})
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)
								[
									SNew(STheatreIconButton)
									.bFlat(true)
									.Width(24.f)
									.Height(24.f)
									.IconSize(16.f)
									.CornerRadius(6.f)
									.Icon(this, &STheatreTimeline::GetHeaderPlayPauseIcon)
									.OnClicked(this, &STheatreTimeline::OnPlayButtonClicked)
								]
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SNew(STheatreIconButton)
									.bFlat(true)
									.Width(24.f)
									.Height(24.f)
									.IconSize(16.f)
									.CornerRadius(6.f)
									.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Stop"))
									.OnClicked(this, &STheatreTimeline::OnStopButtonClicked)
								]
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STheatreBreadcrumb)
							// Leaving the shot mid-bake is refused (UTheatreTimeline::CanLeaveCurrentShot) - grey the
							// "Shots" back segment out rather than let a click silently do nothing.
							.IsEnabled_Lambda([]() -> bool
							{
								const UTheatreTimeline* TSSLambda = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
								return !TSSLambda || TSSLambda->CanLeaveCurrentShot();
							})
							.ToolTipText_Lambda([]() -> FText
							{
								const UTheatreTimeline* TSSLambda = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
								FText Reason;
								return TSSLambda && !TSSLambda->CanLeaveCurrentShot(&Reason) ? Reason : FText::GetEmpty();
							})
							.CurrentIcon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
							.BackLabel(FText::FromString(TEXT("Shots")))
							.CurrentLabel_Lambda([]() -> FText
							{
								UTheatreTimeline* TSSLambda = GEditor->GetEditorSubsystem<UTheatreTimeline>();
								return FText::FromString(TSSLambda && TSSLambda->GetCurrentShot() ? TSSLambda->GetCurrentShot()->ShotName.ToString() : TEXT("Unknown Shot"));
							})
							.OnBackClicked(this, &STheatreTimeline::OnSceneButtonClicked)
						]
						// "/ Take01" breadcrumb segment -- the active take for whichever camera the
						// Camera Console is bound to. Shown only while the console is open (mirrors the
						// Actors/Camera cluster's own Visibility below, just inverted); clicking it opens
						// the take list (MakeTakesSheetContent) instead of the row-click popup 1c
						// originally had, which is dropped.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SBox)
							.Visibility_Lambda([]()
							{
								return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() ? EVisibility::Visible : EVisibility::Collapsed;
							})
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f).VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(FText::FromString("/"))
									.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
									.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
								]
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SAssignNew(TakeBreadcrumbAnchor, SMenuAnchor)
									.Placement(MenuPlacement_BelowAnchor)
									.OnGetMenuContent(this, &STheatreTimeline::MakeTakesSheetContent)
									[
										SNew(SButton)
										.ButtonStyle(FAppStyle::Get(), "NoBorder")
										.ContentPadding(0.f)
										.Cursor(EMouseCursor::Default)
										.OnClicked(this, &STheatreTimeline::OnTakeBreadcrumbClicked)
										[
											SNew(STextBlock)
											.Text(this, &STheatreTimeline::GetActiveTakeLabel)
											.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
											.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
										]
									]
								]
							]
						]
						// Actors/Camera filter + "Add Selected Prim" hide while the Camera Console is
						// open: the outliner below is already filtered down to just that one camera
						// (STimelineOutliner's own console poll), so these no longer apply. No rebuild
						// needed for this -- plain per-frame Visibility, same as everywhere else in this
						// codebase; STimelineOutliner's row filtering is the part that DOES need a poll,
						// since which PRIMS show is data, not just visibility.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SBox)
							.Visibility_Lambda([]()
							{
								return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() ? EVisibility::Collapsed : EVisibility::Visible;
							})
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.Padding(16.f, 0.f, 0.f, 0.f)
								[
									SNew(SBorder)
									.BorderBackgroundColor(this, &STheatreTimeline::GetActorFilterBackgroundColour)
									[
										SNew(STheatreIconButton)
										.bFlat(true)
										.CornerRadius(6.f)
										.Width(0.f)
										.Height(0.f)
										.Label(FText::FromString("Actors"))
										.OnClicked(this, &STheatreTimeline::FilterActors)
									]
								]
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.Padding(5,0)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(FText::FromString("|"))
									.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
									.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
								]
								+ SHorizontalBox::Slot()
								.AutoWidth()
								[
									SNew(SBorder)
									.BorderBackgroundColor(this, &STheatreTimeline::GetCameraFilterBackgroundColour)
									[
										SNew(STheatreIconButton)
										.bFlat(true)
										.CornerRadius(6.f)
										.Width(0.f)
										.Height(0.f)
										.Label(FText::FromString("Camera"))
										.OnClicked(this, &STheatreTimeline::FilterCameras)
									]
								]
								// Temporary button, for testing take rendering; remove once no longer needed.
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.Padding(16.f, 0.f, 0.f, 0.f)
								.VAlign(VAlign_Center)
								[
									SNew(STheatreIconButton)
									.bFlat(true)
									.CornerRadius(6.f)
									.Width(0.f)
									.Height(0.f)
									.Label(FText::FromString("Add Selected Prim"))
									.OnClicked_Lambda([this]()
									{
										UTheatreTimeline* TL = GEditor->GetEditorSubsystem<UTheatreTimeline>();
										if (TL && !CurrentPrim.IsEmpty())
										{
											TL->AddPrimToCurrentShot(CurrentPrim);
										}
										return FReply::Handled();
									})
								]
							]
						]
					]
					.CenterContent()
					[
						MakePlaybackControlsWidget()
					]
					.RightContent()
					[
						SNew(SHorizontalBox)
						// Solve Mocap (TTR-670), just before Render. Shot view only; not tied to a character
						// (the target is picked in Review).
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 6.f, 0.f)
						[
							SNew(STheatreIconButton)
							.Width(0.f)
							.Height(28.f)
							.Label(FText::FromString(TEXT("Solve Mocap")))
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Play"))
							.IconSize(14.f)
							.CornerRadius(6.f)
							.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
							.IsEnabled_Lambda([this]() { FText Reason; return CanSolveMocapNow(Reason); })
							.ToolTipText(this, &STheatreTimeline::GetSolveMocapButtonToolTip)
							.OnClicked(this, &STheatreTimeline::OnSolveMocapButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STheatreIconButton)
							.Width(32.f)
							.Height(32.f)
							.bFlat(true)
							// Was Save (lead, 2026-10-01: "repurpose that to render"); Save remains on the viewport
							// toolbar and autosave. Opens the render menu (STheatreRenderMenu); disabled, with the reason as its tooltip, with no
							// launcher registered.
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
							.IsEnabled_Lambda([this]() { FText Reason; return CanRenderNow(Reason); })
							.ToolTipText(this, &STheatreTimeline::GetRenderButtonToolTip)
							.OnClicked(this, &STheatreTimeline::OnRenderButtonClicked)
						]
					]
					// Collapses the Timeline drawer. The header renders this only because the delegate
					// is bound; see STheatreHeader.
					.OnHideClicked(this, &STheatreTimeline::OnHideClicked)
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					// Add Selected Prim / Save / Refresh / Speed still have no destination
					// in the new header (tracked in Docs/UI_System_Decisions.md
					// § In Progress) — collapsed for now rather than left visible below
					// the new header; content kept as-is underneath for whenever a
					// destination is decided.
					SNew(SBox)
					.Visibility(EVisibility::Collapsed)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(FText::FromString("Add Selected Prim"))
							.OnClicked_Lambda([this]()
							{
								UTheatreTimeline* TL = GEditor->GetEditorSubsystem<UTheatreTimeline>();
								if (TL && !CurrentPrim.IsEmpty())
								{
									TL->AddPrimToCurrentShot(CurrentPrim);
								}
								return FReply::Handled();
							})
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSpacer)
							.Size(FVector2D(20,0))
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							[
								SNew(SSimpleButton)				//Save button
								.Icon(FAppStyle::GetBrush("Icons.Save"))
								.OnClicked(this, &STheatreTimeline::OnSaveButtonClicked)
							]
							+SHorizontalBox::Slot()
							[
								SNew(SSimpleButton)				//Refresh button
								.Icon(FAppStyle::GetBrush("Icons.Refresh"))
								.OnClicked(this, &STheatreTimeline::OnRefreshButtonClicked)
							]
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSpacer)
							.Size(FVector2D(20,0))
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(FText::FromString("Speed : 1.00"))
						]
					]
				]
				+SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot()
					.AutoHeight()
					[
						// Label and ruler share one band, as in the reference, rather than each
						// floating on the track-area background.
						SNew(SBorder)
						.Padding(0)
						.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.RulerBand"))
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							.FillWidth(OutlinerWidthCoef)
							[
								SNew(STheatreSubHeaderStrip)
								.Title(FText::FromString(TEXT("TAKES")))
							]
							+SHorizontalBox::Slot()
							.FillWidth(TrackAreaWidthCoef)
							// Fills the strip's row so the ruler reads as one band with the TAKES
							// label beside it, and so the playhead chip has the row's full height.
							.VAlign(VAlign_Fill)
							[
								SNew(STimeSlider)
								.DesiredSize(FVector2f(100,15))
							]
						]
					]
					+SVerticalBox::Slot()
					.FillHeight(1.f)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.FillWidth(OutlinerWidthCoef)
						[
							//Outliner
							SAssignNew(Outliner, STimelineOutliner, TrackArea)
						]
						+SHorizontalBox::Slot()
						.FillWidth(TrackAreaWidthCoef)
						[
							//Track area
							TrackArea
						]
					]
				]
			]
			]
			// NOTE: the Media Panel used to be an SOverlay slot here, floating above this widget's top
			// edge. It now lives outside this widget entirely (a viewport overlay owned by
			// FTheatreEditorModule) so that collapsing the Timeline drawer leaves the playback controls
			// on screen instead of unmounting them with the panel. See STheatreTimeline.h.
		];
	}
	else
	{
		// The shot-mode outliner's take lists hold strong references to that shot's takes (SListView of TObjectPtr);
		// kept alive here, they would stop the shot from being deleted while the scene view is up.
		Outliner.Reset();

		ChildSlot
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.Padding(0)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STheatreHeader)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Timeline"))
						.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
						.Title(FText::FromString(TEXT("Timeline")))
					.Subtitle_Lambda([]() -> FText
					{
						UTheatreTimeline* TSSLambda = GEditor->GetEditorSubsystem<UTheatreTimeline>();
						return FText::FromString(TSSLambda && TSSLambda->GetScene() ? TSSLambda->GetScene()->GetSceneName().ToString() : TEXT("Unknown Scene"));
					})
					.CenterContent()
					[
						MakePlaybackControlsWidget()
					]
					.RightContent()
					[
						SNew(SHorizontalBox)
						// Scene draft: shot edits waiting to be written. Shown only while there are some.
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							MakeSceneDraftControls()
						]
						// Import Previz (doc 120): a Blender previz export -> this scene. Scene view only.
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 6.f, 0.f)
						[
							// Opens ABOVE (the timeline sits at the bottom); no menu-stack background and no OS popup window,
							// so only the rounded card shows - as the main toolbar's settings menu.
							SAssignNew(PrevizMenuAnchor, SMenuAnchor)
							.Placement(MenuPlacement_AboveAnchor)
							.ShowMenuBackground(false)
							.Method(EPopupMethod::UseCurrentWindow)
							.OnGetMenuContent(this, &STheatreTimeline::MakePrevizMenuContent)
							[
							// Same as the Render button beside it (lead 2026-12-16): a flat 32x32 icon, no label; the tooltip names it.
							SNew(STheatreIconButton)
							.Width(32.f)
							.Height(32.f)
							.bFlat(true)
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.PrevizImport"))
							.IsEnabled_Lambda([this]() { FText Reason; return CanImportPrevizNow(Reason); })
							.ToolTip(STheatreDetailTooltip::MakeText(TAttribute<FText>::CreateSP(this, &STheatreTimeline::GetImportPrevizToolTip)))
							.OnClicked(this, &STheatreTimeline::OnImportPrevizClicked)
							]
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STheatreIconButton)
							.Width(32.f)
							.Height(32.f)
							.bFlat(true)
							// Was Save (lead, 2026-10-01: "repurpose that to render"); Save remains on the viewport
							// toolbar and autosave. Opens the render menu (STheatreRenderMenu); disabled, with the reason as its tooltip, with no
							// launcher registered.
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
							.IsEnabled_Lambda([this]() { FText Reason; return CanRenderNow(Reason); })
							.ToolTip(STheatreDetailTooltip::MakeText(TAttribute<FText>::CreateSP(this, &STheatreTimeline::GetRenderButtonToolTip)))
							.OnClicked(this, &STheatreTimeline::OnRenderButtonClicked)
						]
					]
					// Collapses the Timeline drawer. The header renders this only because the delegate
					// is bound; see STheatreHeader.
					.OnHideClicked(this, &STheatreTimeline::OnHideClicked)
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					// Speed still has no destination in the new header (tracked in
					// Docs/UI_System_Decisions.md § In Progress) — collapsed for now
					// rather than left visible below the new header.
					SNew(SBox)
					.Visibility(EVisibility::Collapsed)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(FText::FromString("Speed : 1.00"))
						]
					]
				]
				+SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot()
					.AutoHeight()
					[
						// Label and ruler share one band, as in the reference, rather than each
						// floating on the track-area background.
						SNew(SBorder)
						.Padding(0)
						.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.RulerBand"))
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							.FillWidth(OutlinerWidthCoef)
							[
								SNew(STheatreSubHeaderStrip)
								.Title(FText::FromString(TEXT("TIMECODE")))
								// Slimmer than the shot view's band; the height saved goes under the row of shots.
								.VerticalPadding(5.f)
							]
							+SHorizontalBox::Slot()
							.FillWidth(TrackAreaWidthCoef)
							// Fills the strip's row so the ruler reads as one band with the
							// TIMECODE label beside it, and gives the playhead chip full height.
							.VAlign(VAlign_Fill)
							[
								SNew(STimeSlider)
								.DesiredSize(FVector2f(100,15))
							]
						]
					]
					+SVerticalBox::Slot()
					.FillHeight(1.f)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.FillWidth(OutlinerWidthCoef)
						[
							//Outliner
							SNew(STimelineSceneOutliner, TrackArea)
						]
						+SHorizontalBox::Slot()
						.FillWidth(TrackAreaWidthCoef)
						[
							//Track area
							TrackArea
						]
					]
				]
			]
			]
			// See the note in the shot-mode branch above: the Media Panel is no longer parented here.
		];
	}
}

void STheatreTimeline::OpenShot(UTheatreShots* Shot)
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->ExitSceneMode();
	}
	bIsInShotMode = true;
	BuildWidget();
}

void STheatreTimeline::PrimSelectionChanged(const FString& NewPrimSelection)
{
	CurrentPrim = NewPrimSelection;
}
