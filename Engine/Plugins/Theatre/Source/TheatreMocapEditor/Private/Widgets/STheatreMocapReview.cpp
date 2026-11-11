// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreMocapReview.h"

#include "TheatreMocapSettings.h"
#include "TheatreMocapUtils.h"
#include "Widgets/STheatreMocapTrimBar.h"
#include "Widgets/STheatreMocapVideoView.h"
#include "Widgets/STheatreMocapPreviewViewport.h"
#include "Widgets/TheatreMocapUi.h"

#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"
#include "USDStageActor.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

using namespace TheatreMocapUi;

namespace
{
	constexpr double ShotFps = 24.0;

	FString SlotName(const FString& Path)
	{
		FString Name = Path;
		int32 Slash = INDEX_NONE;
		if (Name.FindLastChar(TEXT('/'), Slash))
		{
			Name = Name.Mid(Slash + 1);
		}
		return Name;
	}

	void Notify(const FString& Text, bool bSuccess, const FString& Folder = FString())
	{
		FNotificationInfo Info(FText::FromString(Text));
		Info.ExpireDuration = bSuccess ? 8.f : 15.f;
		Info.bUseSuccessFailIcons = true;
		if (!Folder.IsEmpty())
		{
			Info.Hyperlink = FSimpleDelegate::CreateLambda([Folder]() { TheatreMocap::OpenPath(Folder); });
			Info.HyperlinkText = FText::FromString(TEXT("Open folder"));
		}
		if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}
}

void STheatreMocapReview::Construct(const FArguments& InArgs)
{
	Result = InArgs._Result;
	Spec = InArgs._Spec;
	Shot = InArgs._Shot;
	OnCloseRequested = InArgs._OnCloseRequested;
	SolveSeconds = InArgs._SolveSeconds;
	PartLength = FMath::Max(1, Result.LastFrame - Result.FirstFrame + 1) / ShotFps;

	// Exports live inside the shot (user, 2026-11-05): <shot>/exports/mocap/.
	ExportFolder = FPaths::Combine(TheatreMocap::ShotRootFromLayout(Spec.LayoutLayerPath), TEXT("exports"), TEXT("mocap"));
	ExportName = FPaths::GetBaseFilename(Spec.VideoPath).ToLower();

	LoadTargets();

	const TArray<FString> Names = Performers();
	FString Subtitle = FString::Printf(TEXT("Shot %s · %s · %d performer%s"), *Spec.ShotName.ToString(),
		*FPaths::GetCleanFilename(Spec.VideoPath), Names.Num(), Names.Num() > 1 ? TEXT("s") : TEXT(""));
	if (SolveSeconds >= 0.0)
	{
		Subtitle += FString::Printf(TEXT(" · solved in %s"), *TheatreMocap::FormatDurationLong(SolveSeconds));
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Rounded(Panel(), 10.f))
		.Padding(0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[MakeHeader(Subtitle)]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(Rounded(Field(), 0.f))]]
			+ SVerticalBox::Slot().FillHeight(1.f).Padding(20.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)[MakeLeftColumn()]
				+ SHorizontalBox::Slot().AutoWidth().Padding(24.f, 0.f, 0.f, 0.f)
				[
					SNew(SBox).WidthOverride(400.f)[MakeRightColumn()]
				]
			]
		]
	];

	ShowPerformer(Names.IsEmpty() ? FString(TEXT("p1")) : Names[0]);
	ShowPreview();
}

STheatreMocapReview::~STheatreMocapReview()
{
	ClearPreview();
}

TSharedRef<SWidget> STheatreMocapReview::MakeHeader(const FString& Subtitle)
{
	return SNew(SBorder).BorderImage(Rounded(Panel(), 0.f)).Padding(FMargin(20.f, 12.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeText(FText::FromString(FString::Printf(TEXT("%s is ready"), *TheatreMocap::DisplayTakeName(Result.TakeName))), 15, Text(), true)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)[MakeText(FText::FromString(Subtitle), 10, Muted())]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[MakeStepPills(3)]
		];
}

void STheatreMocapReview::TwinPlay()
{
	bWantPlay = true;
	if (Video && !Video->IsPlaying())
	{
		Video->Play();
	}
}

void STheatreMocapReview::TwinOrbit(float Degrees)
{
	if (TheatreView && TheatreView->GetPreviewClient())
	{
		TheatreView->GetPreviewClient()->Orbit(Degrees);
	}
}

bool STheatreMocapReview::TwinSetTarget(const FString& Performer, const FString& TargetName)
{
	if (!Result.Files.Contains(Performer))
	{
		return false;
	}
	if (TargetName.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		ChosenTarget.Add(Performer, FString());
		ShowPreview();
		return true;
	}
	// Manny only, as the dropdown (where other skeletons cannot be picked).
	const FTheatreMocapTarget* Target = Targets.FindByPredicate([&](const FTheatreMocapTarget& T) { return T.Name == TargetName && T.bCompatible; });
	if (!Target)
	{
		return false;
	}
	ChosenTarget.Add(Performer, Target->Path);
	ShowPreview();
	return true;
}

void STheatreMocapReview::RequestClose()
{
	if (Video)
	{
		Video->Pause();
	}
	ClearPreview();
	OnCloseRequested.ExecuteIfBound();
}

FString STheatreMocapReview::StagePath() const
{
	const UTheatreShots* ShotPtr = Shot.Get();
	return ShotPtr && ShotPtr->GetUsdStageActor() ? ShotPtr->GetUsdStageActor()->RootLayer.FilePath : FString();
}

FString STheatreMocapReview::Scope() const
{
	// "/world/<scope>/chr/manny_1" -> "<scope>"
	for (const FTheatreMocapTarget& Target : Targets)
	{
		TArray<FString> Parts;
		Target.Path.ParseIntoArray(Parts, TEXT("/"));
		if (Parts.Num() >= 2)
		{
			return Parts[1];
		}
	}
	return FString();
}

void STheatreMocapReview::ShowPreview()
{
	const FString Stage = StagePath();
	if (Stage.IsEmpty())
	{
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Previews;
	for (const FString& Name : Performers())
	{
		const FString Target = ChosenTarget.FindRef(Name);
		const FTheatreMocapTarget* Info = Targets.FindByPredicate([&](const FTheatreMocapTarget& T) { return T.Path == Target; });
		if (Target.IsEmpty() || !Info || !Info->bCompatible)   // Manny only, as Apply
		{
			continue;
		}
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("name"), Name);
		Entry->SetStringField(TEXT("take_file"), Result.Files[Name]);
		Entry->SetStringField(TEXT("target_path"), Target);
		Entry->SetStringField(TEXT("skel_root_suffix"), Info->SkelRootSuffix);
		Previews.Add(MakeShared<FJsonValueObject>(Entry));
	}
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), Stage);
	Kwargs->SetArrayField(TEXT("previews"), Previews);
	TSharedPtr<FJsonValue> Out;
	FString Error;
	if (!TheatreMocap::CallPython(TEXT("animlib.set_mocap_preview"), Kwargs, Out, Error))
	{
		UE_LOG(LogTheatreMocap, Warning, TEXT("Review: the preview could not be shown: %s"), *Error);
		return;
	}
	bPreviewShown = !Previews.IsEmpty();

	// The Theatre view looks at the previewed character(s) (Perspective only; a shot camera stays as it is).
	const TSharedPtr<FJsonObject> Obj = Out->AsObject();
	const TArray<TSharedPtr<FJsonValue>>* Focus = nullptr;
	if (Obj && Obj->TryGetArrayField(TEXT("focus_ue"), Focus) && Focus->Num() == 3)
	{
		PreviewFocus = FVector((*Focus)[0]->AsNumber(), (*Focus)[1]->AsNumber(), (*Focus)[2]->AsNumber());
		if (TheatreView && TheatreView->GetPreviewClient() && TheatreView->GetPreviewClient()->GetCameraPrim().IsEmpty())
		{
			TheatreView->GetPreviewClient()->FramePoint(PreviewFocus, 520.f);
		}
	}
	if (Video)
	{
		LastSyncedFrame = INDEX_NONE;
		SyncTimeline(Video->GetTime());
	}
}

void STheatreMocapReview::ClearPreview()
{
	if (!bPreviewShown)
	{
		return;
	}
	bPreviewShown = false;
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath());
	Kwargs->SetArrayField(TEXT("previews"), TArray<TSharedPtr<FJsonValue>>());
	TSharedPtr<FJsonValue> Out;
	FString Error;
	if (!TheatreMocap::CallPython(TEXT("animlib.set_mocap_preview"), Kwargs, Out, Error))
	{
		UE_LOG(LogTheatreMocap, Warning, TEXT("Review: the preview could not be removed: %s"), *Error);
	}
}

TArray<FString> STheatreMocapReview::Performers() const
{
	TArray<FString> Names;
	Result.Files.GetKeys(Names);
	Names.Sort();
	return Names;
}

void STheatreMocapReview::LoadTargets()
{
	Targets.Reset();
	TargetsError.Reset();
	UTheatreShots* ShotPtr = Shot.Get();
	if (!ShotPtr || !ShotPtr->GetUsdStageActor() || Result.Files.IsEmpty())
	{
		TargetsError = TEXT("The shot is not open.");
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Paths;
	for (const FString& Prim : ShotPtr->ShotPrims)
	{
		if (Prim.Contains(TEXT("/chr/")))
		{
			Paths.Add(MakeShared<FJsonValueString>(Prim));
		}
	}
	if (Paths.IsEmpty())
	{
		TargetsError = TEXT("This shot has no characters.");
		return;
	}
	TArray<FString> Names = Performers();
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), ShotPtr->GetUsdStageActor()->RootLayer.FilePath);
	Kwargs->SetArrayField(TEXT("prim_paths"), Paths);
	Kwargs->SetStringField(TEXT("take_file"), Result.Files[Names[0]]);
	TSharedPtr<FJsonValue> Out;
	FString Error;
	if (!TheatreMocap::CallPython(TEXT("querylib.list_mocap_targets"), Kwargs, Out, Error))
	{
		TargetsError = FString::Printf(TEXT("Could not read the shot's characters: %s"), *Error);
		return;
	}
	for (const TSharedPtr<FJsonValue>& Value : Out->AsArray())
	{
		const TSharedPtr<FJsonObject> Obj = Value->AsObject();
		if (!Obj)
		{
			continue;
		}
		FTheatreMocapTarget Target;
		Target.Path = Obj->GetStringField(TEXT("path"));
		Target.Name = Obj->GetStringField(TEXT("name"));
		Target.bCompatible = Obj->GetBoolField(TEXT("compatible"));
		Target.Reason = Obj->GetStringField(TEXT("reason"));
		Obj->TryGetStringField(TEXT("asset_path"), Target.AssetPath);
		Obj->TryGetStringField(TEXT("asset_prim"), Target.AssetPrim);
		Obj->TryGetStringField(TEXT("skel_root_suffix"), Target.SkelRootSuffix);
		Targets.Add(Target);
	}
	// Default picks: the first Manny for p1, the next for p2 (never the same one twice).
	TArray<FString> Free;
	for (const FTheatreMocapTarget& Target : Targets)
	{
		if (Target.bCompatible)
		{
			Free.Add(Target.Path);
		}
	}
	for (const FString& Name : Names)
	{
		ChosenTarget.Add(Name, Free.IsEmpty() ? FString() : Free[0]);
		if (!Free.IsEmpty())
		{
			Free.RemoveAt(0);
		}
	}
}

FString STheatreMocapReview::FootageFor(const FString& Performer, double& OutOffset) const
{
	// Two people: each performer's own video (the others painted out), written by the tool for the trimmed part, so
	// it starts at the take's first frame. Otherwise the copy of the source kept in the take (or the original file),
	// which starts at the in point.
	if (Result.Files.Num() > 1 && !Result.JobDir.IsEmpty())
	{
		TArray<FString> Found;
		IFileManager::Get().FindFilesRecursive(Found, *FPaths::Combine(Result.JobDir, TEXT("out")), *FString::Printf(TEXT("*_%s.mp4"), *Performer),
			/*Files*/ true, /*Directories*/ false);
		for (const FString& File : Found)
		{
			if (File.Contains(TEXT("/people/")) || File.Contains(TEXT("\\people\\")))
			{
				OutOffset = 0.0;
				return File;
			}
		}
	}
	OutOffset = FMath::Max(Spec.InSeconds, 0.0);
	const FString Copy = FPaths::Combine(Result.TakeDir, TEXT("source"), FPaths::GetCleanFilename(Spec.VideoPath));
	return FPaths::FileExists(Copy) ? Copy : Spec.VideoPath;
}

void STheatreMocapReview::ShowPerformer(const FString& Performer)
{
	ShownPerformer = Performer;
	const FString File = FootageFor(Performer, FootageOffset);
	if (Video && File != Video->GetPath())
	{
		Video->Open(File);
		bFootageSeeked = false;
	}
}

void STheatreMocapReview::SyncTimeline(double FootageSeconds)
{
	const int32 Frame = Result.FirstFrame + FMath::Clamp(FMath::FloorToInt32((FootageSeconds - FootageOffset) * ShotFps), 0, Result.LastFrame - Result.FirstFrame);
	if (Frame == LastSyncedFrame)
	{
		return;
	}
	LastSyncedFrame = Frame;
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->SetCurrentTime(FFrameNumber(Frame));
	}
}

void STheatreMocapReview::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!Video || !Video->IsReady())
	{
		return;
	}
	if (!bFootageSeeked)
	{
		bFootageSeeked = true;
		Video->Seek(FootageOffset);
	}
	const double T = Video->GetTime();
	if (bWantPlay)
	{
		// All views loop the solved part. The player stops on its own at the file's end, so a stopped player while Play
		// is on, near the end, also means "go round again" (not at the start: Play takes a moment to begin).
		if (T >= FootageOffset + PartLength - 0.02 || (!Video->IsPlaying() && T >= FootageOffset + PartLength - 0.25))
		{
			Video->Seek(FootageOffset);
			Video->Play();
		}
		else if (!Video->IsPlaying())
		{
			// Play pressed before the player was ready (it ignores Play until then), or it stopped by itself: press again.
			// Play on a playing player does nothing, so this is safe every tick.
			Video->Play();
		}
		SyncTimeline(Video->GetTime());
	}
}

TSharedRef<SWidget> STheatreMocapReview::MakeLeftColumn()
{
	const TArray<FString> Names = Performers();
	const bool bTwo = Names.Num() > 1;

	TSharedRef<SVerticalBox> Column = SNew(SVerticalBox);

	// Two people: Show p1 | p2 (each performer's own video beside the preview Mannys).
	if (bTwo)
	{
		TSharedRef<SHorizontalBox> Switch = SNew(SHorizontalBox);
		Switch->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)[MakeText(FText::FromString(TEXT("Show")), 11, Muted())];
		for (const FString& Name : Names)
		{
			Switch->AddSlot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SBox).HeightOverride(28.f).MinDesiredWidth(56.f)
				[
					SNew(SButton)
					.ButtonColorAndOpacity_Lambda([this, Name]() { return FSlateColor(ShownPerformer == Name ? Accent() : ButtonBg()); })
					.HAlign(HAlign_Center).VAlign(VAlign_Center)
					.OnClicked_Lambda([this, Name]() { ShowPerformer(Name); return FReply::Handled(); })
					[
						SNew(STextBlock).Text(FText::FromString(Name)).Font(Font(11, true))
						.ColorAndOpacity(Name == TEXT("p1") ? P1() * FLinearColor(1.2f, 1.2f, 1.2f, 1.f) : P2() * FLinearColor(1.3f, 1.3f, 1.3f, 1.f))
					]
				]
			];
		}
		Column->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)[Switch];
	}

	// Footage | Theatre view, side by side, 260 high (canvas A5).
	Column->AddSlot().AutoHeight()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).HeightOverride(260.f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()[SAssignNew(Video, STheatreMocapVideoView)]
					+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(8.f)
					[
						SNew(SBorder).BorderImage(Rounded(Panel() * FLinearColor(1, 1, 1, 0.85f), 4.f)).Padding(FMargin(6.f, 2.f))
						[
							SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Text2())
							.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("Footage · %s"), *ShownPerformer)); })
						]
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				MakeText(TAttribute<FText>::CreateLambda([this, bTwo]()
				{
					const bool bOwn = bTwo && FootageOffset == 0.0;
					return FText::FromString(bOwn
						? FString::Printf(TEXT("%s alone, the video %s was solved from"), *ShownPerformer, *ShownPerformer)
						: FString::Printf(TEXT("%s · %.1f s"), *FPaths::GetCleanFilename(Spec.VideoPath), PartLength));
				}), 10, Muted())
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6.f, 0.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).HeightOverride(260.f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(SBorder).BorderImage(Rounded(Hex(TEXT("#1E2030")), 6.f)).Padding(0.f)
						[
							SAssignNew(TheatreView, STheatreMocapPreviewViewport)
						]
					]
					+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(8.f)[MakeCameraPicker()]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				// Names the character(s) the take is previewing on: the dropdown's choice, not a stand-in.
				MakeText(TAttribute<FText>::CreateLambda([this]()
				{
					TArray<FString> On;
					for (const FString& Name : Performers())
					{
						const FString Target = ChosenTarget.FindRef(Name);
						if (!Target.IsEmpty())
						{
							On.Add(Performers().Num() > 1 ? FString::Printf(TEXT("%s on %s"), *Name, *SlotName(Target)) : SlotName(Target));
						}
					}
					return FText::FromString(On.IsEmpty()
						? FString(TEXT("Live Theatre view. No character chosen, so nothing is previewing."))
						: FString::Printf(TEXT("Live Theatre view: the take previewing on %s, in step with the footage."), *FString::Join(On, TEXT(", "))));
				}), 10, Muted(), false, true)
			]
		]
	];

	// One transport for both views.
	Column->AddSlot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0.f, 0.f, 10.f, 0.f)
		[
			SNew(SBox).WidthOverride(36.f).HeightOverride(28.f)
			[
				SNew(SButton)
				.ButtonColorAndOpacity(ButtonBg())
				.HAlign(HAlign_Center).VAlign(VAlign_Center)
				.ContentPadding(0.f)
				.ToolTipText(FText::FromString(TEXT("Play / pause all views")))
				.OnClicked_Lambda([this]()
				{
					bWantPlay = !bWantPlay;
					if (bWantPlay)
					{
						Video->Play();
					}
					else
					{
						Video->Pause();
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Text())
					.Text_Lambda([this]() { return FText::FromString(bWantPlay ? TEXT("❚❚") : TEXT("▶")); })
				]
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(STheatreMocapTrimBar)
			.bShowHandles(false)
			.RangeStart_Lambda([this]() { return FootageOffset; })
			.RangeEnd_Lambda([this]() { return FootageOffset + PartLength; })
			.InTime_Lambda([this]() { return FootageOffset; })
			.OutTime_Lambda([this]() { return FootageOffset + PartLength; })
			.Playhead_Lambda([this]() { return Video ? Video->GetTime() : FootageOffset; })
			.OnScrub_Lambda([this](double T) { bWantPlay = false; Video->Pause(); Video->Seek(T); SyncTimeline(T); })
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(10.f, 6.f, 0.f, 0.f)
		[
			MakeText(FText::FromString(FString::Printf(TEXT("%d–%d"), Result.FirstFrame, Result.LastFrame)), 10, Muted())
		]
	];
	Column->AddSlot().AutoHeight()[MakeText(FText::FromString(TEXT("All views play together.")), 10, Muted())];

	// TARGET CHARACTER
	TSharedRef<SVerticalBox> TargetRows = SNew(SVerticalBox);
	for (const FString& Name : Names)
	{
		TargetRows->AddSlot().AutoHeight().Padding(0.f, 3.f)[MakeTargetRow(Name)];
	}
	Column->AddSlot().AutoHeight().Padding(0.f, 14.f, 0.f, 0.f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[MakeSectionLabel(TEXT("TARGET CHARACTER"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)[TargetRows]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			MakeText(FText::FromString(TargetsError.IsEmpty()
				? FString(TEXT("Manny-skeleton characters only (161 joints). Apply swaps the take on that character at once, so you can try another one without solving again."))
				: TargetsError), 10, TargetsError.IsEmpty() ? Muted() : Bad(), false, true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				MakeButton(FText::FromString(bTwo ? TEXT("Apply to 2 characters") : TEXT("Apply")), EButton::Primary,
					FOnClicked::CreateSP(this, &STheatreMocapReview::OnApply),
					TAttribute<bool>::CreateLambda([this]() { return TargetsError.IsEmpty(); }))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)
			[
				MakeText(TAttribute<FText>::CreateLambda([this]() { return FText::FromString(ApplyMessage); }), 10, Good(), false, true)
			]
		]
	];

	Column->AddSlot().FillHeight(1.f)[SNullWidget::NullWidget];
	Column->AddSlot().AutoHeight()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			MakeButton(FText::FromString(TEXT("Discard Mocap")), EButton::Destructive, FOnClicked::CreateSP(this, &STheatreMocapReview::OnDiscard))
		]
	];
	return Column;
}

TSharedRef<SWidget> STheatreMocapReview::MakeTargetRow(const FString& Performer)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
		[
			SNew(SBox).WidthOverride(28.f)
			[
				MakeText(FText::FromString(Performer), 12, Performer == TEXT("p1") ? P1() * FLinearColor(1.2f, 1.2f, 1.2f, 1.f) : P2() * FLinearColor(1.3f, 1.3f, 1.3f, 1.f), true)
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)[MakeText(FText::FromString(TEXT("Apply to")), 11, Muted())]
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(SComboButton)
			.ButtonColorAndOpacity(ButtonBg())
			.ButtonContent()
			[
				SNew(STextBlock).Font(Font(11)).ColorAndOpacity(Text())
				.Text_Lambda([this, Performer]()
				{
					const FString* Chosen = ChosenTarget.Find(Performer);
					return FText::FromString(Chosen && !Chosen->IsEmpty() ? SlotName(*Chosen) : FString(TEXT("Not applied")));
				})
			]
			.OnGetMenuContent_Lambda([this, Performer]()
			{
				FMenuBuilder Menu(true, nullptr);
				for (const FTheatreMocapTarget& Target : Targets)
				{
					const FString Path = Target.Path;
					// Manny only (user rule 2026-11-05): other skeletons are shown, never selectable.
					Menu.AddMenuEntry(
						FText::FromString(Target.bCompatible ? Target.Name : FString::Printf(TEXT("%s · %s"), *Target.Name, *Target.Reason)),
						FText::FromString(Target.bCompatible ? Path : FString(TEXT("Not a Manny character: mocap takes apply to Manny only."))),
						FSlateIcon(),
						FUIAction(
							FExecuteAction::CreateLambda([this, Performer, Path]() { ChosenTarget.Add(Performer, Path); ShowPreview(); }),
							FCanExecuteAction::CreateLambda([bOk = Target.bCompatible]() { return bOk; })));
				}
				Menu.AddMenuEntry(FText::FromString(TEXT("Not applied")), FText::FromString(TEXT("This performer goes on no character.")), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([this, Performer]() { ChosenTarget.Add(Performer, FString()); ShowPreview(); })));
				return Menu.MakeWidget();
			})
		];
}

TSharedRef<SWidget> STheatreMocapReview::MakeCameraPicker()
{
	return SNew(SComboButton)
		.ButtonColorAndOpacity(Panel() * FLinearColor(1, 1, 1, 0.9f))
		.ToolTipText(FText::FromString(TEXT("The camera this Theatre view looks through.")))
		.ButtonContent()
		[
			SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Text2())
			.Text_Lambda([this]()
			{
				const FString Prim = TheatreView && TheatreView->GetPreviewClient() ? TheatreView->GetPreviewClient()->GetCameraPrim() : FString();
				return FText::FromString(FString::Printf(TEXT("Camera: %s"), Prim.IsEmpty() ? TEXT("Perspective (free)") : *SlotName(Prim)));
			})
		]
		.OnGetMenuContent_Lambda([this]()
		{
			FMenuBuilder Menu(true, nullptr);
			Menu.AddMenuEntry(FText::FromString(TEXT("Filmed camera · not built yet")),
				FText::FromString(TEXT("The camera matched to the video. It needs a tiled floor in the video to measure the lens, and is not in Theatre yet.")),
				FSlateIcon(), FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
			if (UTheatreShots* ShotPtr = Shot.Get())
			{
				for (const FString& Prim : ShotPtr->ShotPrims)
				{
					if (!Prim.Contains(TEXT("/cameras/")))
					{
						continue;
					}
					TWeakObjectPtr<UTheatreShots> WeakShot = Shot;
					Menu.AddMenuEntry(FText::FromString(SlotName(Prim)), FText::FromString(Prim), FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([this, WeakShot, Prim]()
						{
							if (UTheatreShots* S = WeakShot.Get(); S && TheatreView && TheatreView->GetPreviewClient())
							{
								TheatreView->GetPreviewClient()->SetCameraPrim(Prim, S->GetUsdStageActor());
							}
						})));
				}
			}
			Menu.AddMenuEntry(FText::FromString(TEXT("Perspective (free)")), FText::FromString(TEXT("Orbit and fly freely, as in any viewport.")), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([this]()
				{
					if (TheatreView && TheatreView->GetPreviewClient())
					{
						TheatreView->GetPreviewClient()->SetCameraPrim(FString(), nullptr);
						TheatreView->GetPreviewClient()->FramePoint(PreviewFocus, 520.f);
					}
				})));
			return Menu.MakeWidget();
		});
}

TSharedRef<SWidget> STheatreMocapReview::MakeRightColumn()
{
	auto Fact = [](const FString& Key, const FString& Value, bool bMono = false)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(76.f)[MakeText(FText::FromString(Key), 10, Muted())]]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(STextBlock).Text(FText::FromString(Value)).Font(bMono ? Mono(9) : Font(10)).ColorAndOpacity(Text()).AutoWrapText(true)
			];
	};
	const int32 Frames = Result.LastFrame - Result.FirstFrame + 1;

	return SNew(SVerticalBox)
		// THE TAKE
		+ SVerticalBox::Slot().AutoHeight()[MakeSectionLabel(TEXT("THE TAKE"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SBorder).BorderImage(Rounded(Field(), 6.f)).Padding(12.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)[Fact(TEXT("Frames"), FString::Printf(TEXT("%d–%d (%d) · 24 fps"), Result.FirstFrame, Result.LastFrame, Frames))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)[Fact(TEXT("Skeleton"), TEXT("Manny, 161 joints"))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)[Fact(TEXT("Folder"), FString::Printf(TEXT(".../%s/takes/mocap/%s/"), *Spec.ShotName.ToString(), *Result.TakeName), true)]
			]
		]
		// EXPORT
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 18.f, 0.f, 0.f)[MakeSectionLabel(TEXT("EXPORT"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(44.f)[MakeText(FText::FromString(TEXT("Folder")), 10, Muted())]]
			// Fixed: inside the shot (user, 2026-11-05). No chooser.
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(Mono(9)).ColorAndOpacity(Text2())
				.Text(FText::FromString(FString::Printf(TEXT(".../%s/exports/mocap/"), *Spec.ShotName.ToString())))
				.ToolTipText(FText::FromString(ExportFolder))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(44.f)[MakeText(FText::FromString(TEXT("Name")), 10, Muted())]]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).HeightOverride(28.f)
				[
					SNew(SBorder).BorderImage(Rounded(ButtonBg(), 4.f)).Padding(FMargin(8.f, 0.f)).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("mocap_"))).Font(Mono(10)).ColorAndOpacity(Muted())
					]
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SBox).HeightOverride(28.f)
				[
					SNew(SEditableTextBox)
					.Font(Mono(10))
					.Text_Lambda([this]() { return FText::FromString(ExportName); })
					.OnTextChanged_Lambda([this](const FText& NewText) { ExportName = NewText.ToString(); })
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SBorder).BorderImage(Rounded(Field(), 6.f)).Padding(FMargin(12.f, 8.f))
			[
				SNew(STextBlock).Font(Mono(9)).ColorAndOpacity(Text()).AutoWrapText(true)
				.Text_Lambda([this]()
				{
					TArray<FString> Lines;
					Lines.Add(FString::Printf(TEXT(".../%s/exports/mocap/"), *Spec.ShotName.ToString()));
					for (const FString& P : Performers())
					{
						Lines.Add(ExportFileName(P));
					}
					return FText::FromString(FString::Join(Lines, TEXT("\n")));
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			MakeText(FText::FromString(TEXT("A copy of the take's USD, renamed, in the shot's exports/mocap folder. Export also closes Review; whatever you applied stays applied.")), 10, Muted(), false, true)
		]
		+ SVerticalBox::Slot().FillHeight(1.f)[SNullWidget::NullWidget]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeButton(FText::FromString(TEXT("Export")), EButton::Primary, FOnClicked::CreateSP(this, &STheatreMocapReview::OnExport),
				TAttribute<bool>::CreateLambda([this]() { return !SanitizedExportName().IsEmpty(); }), 42.f)
		];
}

FString STheatreMocapReview::SanitizedExportName() const
{
	FString Out;
	for (const TCHAR Ch : ExportName.TrimStartAndEnd())
	{
		if (FChar::IsAlnum(Ch) && Ch < 128)
		{
			Out.AppendChar(FChar::ToLower(Ch));
		}
		else if (Ch == TEXT('_') || Ch == TEXT('-') || Ch == TEXT(' '))
		{
			Out.AppendChar(TEXT('_'));
		}
	}
	return Out;
}

FString STheatreMocapReview::ExportFileName(const FString& Performer) const
{
	const FString Name = SanitizedExportName();
	return Result.Files.Num() > 1
		? FString::Printf(TEXT("mocap_%s_%s.usda"), *Name, *Performer)
		: FString::Printf(TEXT("mocap_%s.usda"), *Name);
}

void STheatreMocapReview::RemoveApplied(UTheatreShots& InShot, const FString& Performer)
{
	if (const TWeakObjectPtr<UTheatreAnimTake>* Existing = Applied.Find(Performer))
	{
		if (UTheatreAnimTake* Take = Existing->Get())
		{
			InShot.RemoveTake(Take);
		}
	}
	Applied.Remove(Performer);
	AppliedTo.Remove(Performer);
}

bool STheatreMocapReview::ApplyOne(UTheatreShots& InShot, const FString& Performer, const FString& TargetPath, FString& OutError)
{
	const FString* File = Result.Files.Find(Performer);
	if (!File)
	{
		OutError = FString::Printf(TEXT("%s has no file in this take"), *Performer);
		return false;
	}
	// Manny only, enforced here too (user rule 2026-11-05).
	const FTheatreMocapTarget* Target = Targets.FindByPredicate([&](const FTheatreMocapTarget& T) { return T.Path == TargetPath; });
	if (!Target || !Target->bCompatible)
	{
		OutError = FString::Printf(TEXT("%s is not a Manny character; mocap takes apply to Manny only"), *SlotName(TargetPath));
		return false;
	}
	if (const FString* Current = AppliedTo.Find(Performer); Current && *Current == TargetPath && Applied.FindRef(Performer).IsValid())
	{
		return true;   // already on it
	}
	RemoveApplied(InShot, Performer);

	UTheatreAnimTake* Take = Cast<UTheatreAnimTake>(InShot.AddTakeForPrim(TargetPath, UTheatreAnimTake::StaticClass(), /*bIsCamera*/ false));
	if (!Take)
	{
		OutError = FString::Printf(TEXT("could not add a take to %s"), *SlotName(TargetPath));
		return false;
	}
	const FName SectionName(*FString::Printf(TEXT("%s · %s"), *TheatreMocap::DisplayTakeName(Result.TakeName), *Performer));
	if (!Take->InitFromFile(*File, SectionName, Result.LastFrame - Result.FirstFrame + 1))
	{
		InShot.RemoveTake(Take);
		OutError = FString::Printf(TEXT("could not fill the take on %s"), *SlotName(TargetPath));
		return false;
	}
	InShot.ActivateTakeForPrim(Take, TargetPath);
	Applied.Add(Performer, Take);
	AppliedTo.Add(Performer, TargetPath);
	return true;
}

FReply STheatreMocapReview::OnApply()
{
	UTheatreShots* ShotPtr = Shot.Get();
	if (!ShotPtr)
	{
		return FReply::Handled();
	}
	// Two performers on one character would leave only the second.
	TSet<FString> Used;
	for (const TPair<FString, FString>& Pair : ChosenTarget)
	{
		if (Pair.Value.IsEmpty())
		{
			continue;
		}
		if (Used.Contains(Pair.Value))
		{
			FTheatreMocapCard Card;
			Card.Title = TEXT("Two performers on one character");
			Card.Body = FString::Printf(TEXT("p1 and p2 both point at %s. Pick a different character for one of them, or Not applied."), *SlotName(Pair.Value));
			Card.Buttons = { { TEXT("OK"), EButton::Primary } };
			Card.Show();
			return FReply::Handled();
		}
		Used.Add(Pair.Value);
	}

	TArray<FString> Done, Problems;
	for (const FString& Performer : Performers())
	{
		const FString Target = ChosenTarget.FindRef(Performer);
		if (Target.IsEmpty())
		{
			if (AppliedTo.Contains(Performer))
			{
				RemoveApplied(*ShotPtr, Performer);
				Done.Add(FString::Printf(TEXT("%s removed"), *Performer));
			}
			continue;
		}
		FString Error;
		if (ApplyOne(*ShotPtr, Performer, Target, Error))
		{
			Done.Add(FString::Printf(TEXT("%s on %s"), *Performer, *SlotName(Target)));
		}
		else
		{
			Problems.Add(FString::Printf(TEXT("%s: %s"), *Performer, *Error));
		}
	}
	ApplyMessage = Done.IsEmpty() ? FString() : FString::Printf(TEXT("Applied: %s."), *FString::Join(Done, TEXT(", ")));
	if (!Done.IsEmpty() && Problems.IsEmpty())
	{
		ClearPreview();
	}
	if (!Problems.IsEmpty())
	{
		FTheatreMocapCard Card;
		Card.Title = TEXT("Not applied");
		Card.Body = FString::Join(Problems, TEXT("\n"));
		Card.Buttons = { { TEXT("OK"), EButton::Primary } };
		Card.Show();
	}
	if (Video)
	{
		SyncTimeline(Video->GetTime());
	}
	return FReply::Handled();
}

FReply STheatreMocapReview::OnExport()
{
	const FString Folder = FPaths::ConvertRelativePathToFull(ExportFolder);
	if (!IFileManager::Get().MakeDirectory(*Folder, true))
	{
		Notify(FString::Printf(TEXT("Export failed: could not create %s"), *Folder), false);
		return FReply::Handled();   // Review stays open
	}

	TArray<FString> Existing;
	for (const FString& P : Performers())
	{
		if (FPaths::FileExists(FPaths::Combine(Folder, ExportFileName(P))))
		{
			Existing.Add(ExportFileName(P));
		}
	}
	TWeakPtr<STheatreMocapReview> Weak = StaticCastSharedRef<STheatreMocapReview>(AsShared());
	if (!Existing.IsEmpty())
	{
		FTheatreMocapCard Card;
		Card.Kind = FTheatreMocapCard::EKind::Warning;
		Card.Title = TEXT("Replace the existing export?");
		Card.Body = FString::Printf(TEXT("%s already exists in %s."), *FString::Join(Existing, TEXT(", ")), *Folder);
		Card.Buttons = { { TEXT("Replace"), EButton::Destructive }, { TEXT("Back"), EButton::Primary } };
		Card.Show([Weak, Folder](int32 Choice)
		{
			// Replace: export and close. Back: stay in Review (e.g. to change the name).
			if (TSharedPtr<STheatreMocapReview> Self = Weak.Pin(); Self && Choice == 0 && Self->WriteExport(Folder))
			{
				Self->RequestClose();
			}
		});
		return FReply::Handled();
	}
	if (WriteExport(Folder))
	{
		RequestClose();
	}
	return FReply::Handled();
}

bool STheatreMocapReview::WriteExport(const FString& Folder)
{
	TArray<FString> Written;
	for (const FString& P : Performers())
	{
		const FString Dest = FPaths::Combine(Folder, ExportFileName(P));
		if (IFileManager::Get().Copy(*Dest, *Result.Files[P], /*Replace*/ true) != COPY_OK)
		{
			Notify(FString::Printf(TEXT("Export failed: could not write %s"), *Dest), false);
			return false;   // Review stays open
		}
		Written.Add(ExportFileName(P));
	}
	Notify(FString::Printf(TEXT("Exported %s"), *FString::Join(Written, TEXT(", "))), true, Folder);
	return true;
}

FReply STheatreMocapReview::OnDiscard()
{
	FTheatreMocapCard Card;
	Card.Kind = FTheatreMocapCard::EKind::Warning;
	Card.Title = FString::Printf(TEXT("Discard %s?"), *TheatreMocap::DisplayTakeName(Result.TakeName));
	Card.Body = FString::Printf(TEXT("It comes off every character it is applied to (their previous take plays again) and its folder is deleted: %s"), *Result.TakeDir);
	Card.Buttons = { { TEXT("Discard"), EButton::Destructive }, { TEXT("Keep"), EButton::Primary } };
	TWeakPtr<STheatreMocapReview> Weak = StaticCastSharedRef<STheatreMocapReview>(AsShared());
	Card.Show([Weak](int32 Choice)
	{
		if (TSharedPtr<STheatreMocapReview> Self = Weak.Pin(); Self && Choice == 0)
		{
			Self->DoDiscard();
		}
	});
	return FReply::Handled();
}

void STheatreMocapReview::DoDiscard()
{
	ClearPreview();
	if (Video)
	{
		Video->Pause();
		Video->Open(FString());
	}
	if (UTheatreShots* ShotPtr = Shot.Get())
	{
		// Every take in the shot that plays a file from this folder, not only the ones this Review made.
		FString Prefix = FPaths::ConvertRelativePathToFull(Result.TakeDir);
		FPaths::NormalizeDirectoryName(Prefix);
		TArray<UTheatreTakeBase*> ToRemove;
		for (const FString& Prim : ShotPtr->ShotPrims)
		{
			for (const TObjectPtr<UTheatreTakeBase>& Take : ShotPtr->GetTakesForPrim(Prim))
			{
				FString TakePath = FPaths::ConvertRelativePathToFull(Take ? Take->GetTakeUsdPath() : FString());
				FPaths::NormalizeFilename(TakePath);
				if (Take && Take->IsA<UTheatreAnimTake>() && TakePath.StartsWith(Prefix + TEXT("/"), ESearchCase::IgnoreCase))
				{
					ToRemove.AddUnique(Take);
				}
			}
		}
		for (UTheatreTakeBase* Take : ToRemove)
		{
			ShotPtr->RemoveTake(Take);
		}
	}
	Applied.Reset();
	AppliedTo.Reset();
	const bool bDeleted = IFileManager::Get().DeleteDirectory(*Result.TakeDir, /*RequireExists*/ false, /*Tree*/ true);
	Notify(bDeleted ? FString::Printf(TEXT("%s discarded."), *TheatreMocap::DisplayTakeName(Result.TakeName))
		: FString::Printf(TEXT("%s removed from the characters, but its folder could not be deleted: %s"), *TheatreMocap::DisplayTakeName(Result.TakeName), *Result.TakeDir),
		bDeleted);
	OnCloseRequested.ExecuteIfBound();
}
