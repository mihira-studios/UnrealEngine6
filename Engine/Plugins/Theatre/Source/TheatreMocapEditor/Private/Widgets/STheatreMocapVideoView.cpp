// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreMocapVideoView.h"

#include "Widgets/TheatreMocapUi.h"

#include "FileMediaSource.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

void STheatreMocapVideoView::Construct(const FArguments& InArgs)
{
	using namespace TheatreMocapUi;

	Player = NewObject<UMediaPlayer>(GetTransientPackage());
	Player->PlayOnOpen = false;
	Player->SetLooping(false);
	Texture = NewObject<UMediaTexture>(GetTransientPackage());
	Texture->AutoClear = true;
	Texture->ClearColor = FLinearColor::Black;
	Texture->SetMediaPlayer(Player);
	Texture->UpdateResource();
	Brush.SetResourceObject(Texture);
	Brush.ImageSize = FVector2D(1920.f, 1080.f);
	Brush.DrawAs = ESlateBrushDrawType::Image;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Rounded(Hex(TEXT("#1E2030")), 6.f))
		.Padding(0.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SScaleBox)
				.Stretch(EStretch::ScaleToFit)
				[
					SNew(SImage)
					.Image(&Brush)
					.Visibility_Lambda([this]() { return bReady ? EVisibility::Visible : EVisibility::Hidden; })
				]
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STheatreMocapVideoView::GetStatusText)
				.Font(Font(11))
				.ColorAndOpacity(Muted())
				.Visibility_Lambda([this]() { return bReady ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
			]
		]
	];

	if (!InArgs._VideoPath.IsEmpty())
	{
		Open(InArgs._VideoPath);
	}
}

STheatreMocapVideoView::~STheatreMocapVideoView()
{
	if (Player)
	{
		Player->Close();
	}
}

void STheatreMocapVideoView::Open(const FString& InPath)
{
	Path = InPath;
	bReady = false;
	bFailed = false;
	Duration = 0.0;
	FrameRate = 0.0;
	Dimensions = FIntPoint::ZeroValue;
	PendingSeek = -1.0;
	Player->Close();
	Source = NewObject<UFileMediaSource>(GetTransientPackage());
	Source->SetFilePath(InPath);
	if (!Player->OpenSource(Source))
	{
		bFailed = true;
	}
}

FText STheatreMocapVideoView::GetStatusText() const
{
	if (Path.IsEmpty())
	{
		return FText::FromString(TEXT("No video"));
	}
	return FText::FromString(bFailed ? TEXT("Could not open this video") : TEXT("Opening the video..."));
}

void STheatreMocapVideoView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!Player || bReady || bFailed || Path.IsEmpty())
	{
		return;
	}
	if (Player->HasError())
	{
		bFailed = true;
		return;
	}
	if (Player->IsReady())
	{
		Duration = Player->GetDuration().GetTotalSeconds();
		FrameRate = Player->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);
		Dimensions = Player->GetVideoTrackDimensions(INDEX_NONE, INDEX_NONE);
		if (Dimensions.X > 0 && Dimensions.Y > 0)
		{
			Brush.ImageSize = FVector2D(Dimensions);
		}
		bReady = true;
		if (PendingSeek >= 0.0)
		{
			Seek(PendingSeek);
		}
	}
}

bool STheatreMocapVideoView::IsPlaying() const
{
	return Player && Player->IsPlaying();
}

void STheatreMocapVideoView::Play()
{
	if (Player && bReady)
	{
		Player->Play();
	}
}

void STheatreMocapVideoView::Pause()
{
	if (Player && bReady)
	{
		Player->Pause();
	}
}

void STheatreMocapVideoView::Seek(double Seconds)
{
	if (!Player)
	{
		return;
	}
	if (!bReady)
	{
		PendingSeek = Seconds;
		return;
	}
	PendingSeek = -1.0;
	Player->Seek(FTimespan::FromSeconds(FMath::Clamp(Seconds, 0.0, FMath::Max(Duration, 0.0))));
}

double STheatreMocapVideoView::GetTime() const
{
	return Player && bReady ? Player->GetTime().GetTotalSeconds() : 0.0;
}

void STheatreMocapVideoView::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Player);
	Collector.AddReferencedObject(Texture);
	Collector.AddReferencedObject(Source);
}
