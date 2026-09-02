// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#include "Widgets/STheatreTimeline.h"

#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "SSimpleButton.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "Widgets/STheatreBreadcrumb.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STimeSlider.h"
#include "Widgets/STimelineOutliner.h"
#include "Widgets/STimelineSceneOutliner.h"
#include "Widgets/STimelineTrackArea.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SOverlay.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "TheatreStatics.h"
#include "USDStageActor.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

void STheatreTimeline::Construct(const FArguments& InArgs)
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->OnShotLoaded.AddSP(this, &STheatreTimeline::OpenShot);
		TSS->PrimSelectionChanged.AddSP(this, &STheatreTimeline::PrimSelectionChanged);
	}

	BuildWidget();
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

void STheatreTimeline::ExitToSceneView()
{
	//Unload current shot
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS)
		return; //FReply::Handled();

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
			const float Fps         = TSS->GetTargetFrameRate();
			const float MasterStart = (float)CurrentShot->StartFrame.Value;
			const float ShotStart   = (float)CurrentShot->ShotStartFrame.Value;
			const float ShotEnd     = ShotStart + CurrentShot->ShotDuration * Fps;

			UTheatreStatics::ExitShot(SceneStagePath,
									  CurrentShot->ShotName.ToString(),
									  MasterStart, ShotStart, ShotEnd, CurrentShot->ActiveCamera);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("OnSceneButtonClicked: no stage actor / root layer; skipping ExitShot"));
		}
	}

	TSS->UnloadShot();

	if (!SceneStagePath.IsEmpty())
	{
		TSS->EnterSceneMode(SceneStagePath);
	}

	bIsInShotMode = false;
	BuildWidget();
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
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SNumericEntryBox<int>)
			.AllowSpin(true)
			.MinDesiredValueWidth(100)
			.Value(this, &STheatreTimeline::GetPlaybackStartFrameNumber)
			.MaxValue(this, &STheatreTimeline::GetPlaybackEndFrameNumber)
			.MaxSliderValue(this, &STheatreTimeline::GetPlaybackEndFrameNumber)
			.MinSliderValue(0)
			.OnValueChanged(SNumericEntryBox<int>::FOnValueChanged::CreateLambda([](int NewValue)
			{
				if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
				{
					TSS->SetStartFrame(FMath::Min(NewValue, TSS->GetEndFrame().Value));
				}
			}))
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
			SNew(SNumericEntryBox<int>)
			.AllowSpin(true)
			.MinDesiredValueWidth(100)
			.Value(this, &STheatreTimeline::GetPlaybackEndFrameNumber)
			.MinValue(this, &STheatreTimeline::GetPlaybackStartFrameNumber)
			.MinSliderValue(this, &STheatreTimeline::GetPlaybackStartFrameNumber)
			.MaxSliderValue(7200)
			.OnValueChanged(SNumericEntryBox<int>::FOnValueChanged::CreateLambda([](int NewValue)
			{
				if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
				{
					TSS->SetEndFrame(FMath::Max(NewValue, TSS->GetStartFrame().Value));
				}
			}))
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
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STheatreBreadcrumb)
							.CurrentIcon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
							.BackLabel(FText::FromString(TEXT("Shots")))
							.CurrentLabel_Lambda([]() -> FText
							{
								UTheatreTimeline* TSSLambda = GEditor->GetEditorSubsystem<UTheatreTimeline>();
								return FText::FromString(TSSLambda && TSSLambda->GetCurrentShot() ? TSSLambda->GetCurrentShot()->ShotName.ToString() : TEXT("Unknown Shot"));
							})
							.OnBackClicked(this, &STheatreTimeline::OnSceneButtonClicked)
						]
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
					.CenterContent()
					[
						MakePlaybackControlsWidget()
					]
					.RightContent()
					[
						SNew(STheatreIconButton)
						.Width(32.f)
						.Height(32.f)
						.bFlat(true)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Save"))
						.OnClicked(this, &STheatreTimeline::OnSaveButtonClicked)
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
						SNew(STheatreIconButton)
						.Width(32.f)
						.Height(32.f)
						.bFlat(true)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Save"))
						.OnClicked(this, &STheatreTimeline::OnSaveButtonClicked)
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
