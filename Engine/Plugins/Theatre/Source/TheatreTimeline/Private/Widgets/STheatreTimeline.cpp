// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#include "Widgets/STheatreTimeline.h"

#include "FTheatreAppStyle.h"
#include "SSimpleButton.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STimeSlider.h"
#include "Widgets/STimelineOutliner.h"
#include "Widgets/STimelineSceneOutliner.h"
#include "Widgets/STimelineTrackArea.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "TheatreStatics.h"
#include "USDStageActor.h"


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

FReply STheatreTimeline::OnSceneButtonClicked()
{
	//Unload current shot
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS)
		return FReply::Handled();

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
									  MasterStart, ShotStart, ShotEnd);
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
			SNew(SBorder)
			.Padding(0)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SSimpleButton)
						.Icon(FAppStyle::GetBrush("Launcher.Back.Small"))
						.OnClicked(this, &STheatreTimeline::OnSceneButtonClicked)
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(5,0)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString("|"))
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TSS && TSS->GetCurrentShot() ? TSS->GetCurrentShot()->ShotName.ToString() : "Unknown Shot"))
					]
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBorder)
						.BorderBackgroundColor(this, &STheatreTimeline::GetActorFilterBackgroundColour)
						[
							SNew(SSimpleButton)
							.Text(FText::FromString("Actors"))
							.OnClicked(this, &STheatreTimeline::FilterActors)
						]
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(5,0)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString("|"))
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBorder)
						.BorderBackgroundColor(this, &STheatreTimeline::GetCameraFilterBackgroundColour)
						[
							SNew(SSimpleButton)
							.Text(FText::FromString("Camera"))
							.OnClicked(this, &STheatreTimeline::FilterCameras)
						]
					]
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
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSimpleButton)				//Rewind button
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Rewind"))
							.OnClicked(this, &STheatreTimeline::OnRewindButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSimpleButton)				//Stop button
							.Icon(FAppStyle::GetBrush("Sequencer.Stop"))
							.OnClicked(this, &STheatreTimeline::OnStopButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSimpleButton)				//Play button
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Play"))
							.OnClicked(this, &STheatreTimeline::OnPlayButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(this, &STheatreTimeline::GetTimeText)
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
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(FText::FromString("FPS : 24"))
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSpacer)
							.Size(FVector2D(10,0))
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(FText::FromString("Speed : 1.00"))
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
						MakePlaybackControlsWidget()
					]
				]
				+SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.FillWidth(OutlinerWidthCoef)
						[
							SNullWidget::NullWidget
						]
						+SHorizontalBox::Slot()
						.FillWidth(TrackAreaWidthCoef)
						[
							SNew(STimeSlider)
							.DesiredSize(FVector2f(100,15))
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
		];
	}
	else
	{
		ChildSlot
		[
			SNew(SBorder)
			.Padding(0)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(5,0)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TSS && TSS->GetScene() ? TSS->GetScene()->GetSceneName().ToString() : "Unknown Scene"))
					]
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSimpleButton)				//Rewind button
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Rewind"))
							.OnClicked(this, &STheatreTimeline::OnRewindButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSimpleButton)				//Stop button
							.Icon(FAppStyle::GetBrush("Sequencer.Stop"))
							.OnClicked(this, &STheatreTimeline::OnStopButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSimpleButton)				//Play button
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Play"))
							.OnClicked(this, &STheatreTimeline::OnPlayButtonClicked)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(this, &STheatreTimeline::GetTimeText)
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
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(FText::FromString("FPS : 24"))
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSpacer)
							.Size(FVector2D(10,0))
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(FText::FromString("Speed : 1.00"))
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
						MakePlaybackControlsWidget()
					]
				]
				+SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.FillWidth(OutlinerWidthCoef)
						[
							SNullWidget::NullWidget
						]
						+SHorizontalBox::Slot()
						.FillWidth(TrackAreaWidthCoef)
						[
							SNew(STimeSlider)
							.DesiredSize(FVector2f(100,15))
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
