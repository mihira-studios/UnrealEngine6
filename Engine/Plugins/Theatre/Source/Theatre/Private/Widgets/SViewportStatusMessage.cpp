// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 05/02/2026

#include "Widgets/SViewportStatusMessage.h"

#include "FTheatreAppStyle.h"
#include "LevelEditor.h"
#include "SLevelViewport.h"
#include "Widgets/Images/SThrobber.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Layout/SSpacer.h"

TSharedPtr<SHorizontalBox> StatusWidgetsContainer;
TMap<void*, TSharedPtr<SViewportStatusMessage>> Widgets;

void SViewportStatusMessage::Construct(FArguments Args)
{
	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.HAlign(HAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(32)
			.HeightOverride(32)
			[
				SNew(SCircularThrobber)				//Throbber to show a process is active
				.NumPieces(8)
				.Period(2)
				.Radius(12)
			]
		]
		+SVerticalBox::Slot()
		[
			SAssignNew(MessageBox, STextBlock)		//Message box
		]
	];
}

void SViewportStatusMessage::CreateStatusMessageWidget(void* Owner, const FText& Message)
{
	//Remove any existing widgets for owner
	RemoveStatusMessageWidget(Owner);
	
	//Create new message widget
	TSharedPtr<SViewportStatusMessage> Widget = SNew(SViewportStatusMessage);
	Widget->SetMessage(Message);
	
	//Add widget to list
	Widgets.Add(Owner, Widget);
	
	//If the viewport does not already have a container for message widgets, create it now
	if (!StatusWidgetsContainer.IsValid())
	{
		StatusWidgetsContainer = SNew(SHorizontalBox);
		FLevelEditorModule& LevelEditorModule =	FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		TSharedPtr<SLevelViewport> Editor = LevelEditorModule.GetFirstActiveLevelViewport();
		// Standalone Theatre shell has no Level Editor viewport, so there is no LE overlay
		// host - GetFirstActiveLevelViewport() returns null. Guard rather than crash. (The
		// viewport-status overlay is re-hosted on the shell's viewport as follow-up work.)
		if (!Editor.IsValid())
		{
			return;
		}
		Editor->AddOverlayWidget(SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SSpacer)
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			[
				SNew(SBorder)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
				[
					StatusWidgetsContainer.ToSharedRef()
				]
			]
			);
	}
	
	//Add widget to container
	StatusWidgetsContainer->AddSlot().AttachWidget(Widget.ToSharedRef());
}

void SViewportStatusMessage::SetMessageText(void* Owner, const FText& Message)
{
	if (TSharedPtr<SViewportStatusMessage>* WidgetPtr = Widgets.Find(Owner))
	{
		if (TSharedPtr<SViewportStatusMessage> Widget = *WidgetPtr)
		{
			Widget->SetMessage(Message);
		}
	}
}

void SViewportStatusMessage::RemoveStatusMessageWidget(void* Owner)
{
	if (TSharedPtr<SViewportStatusMessage>* WidgetPtr = Widgets.Find(Owner))
	{
		if (TSharedPtr<SViewportStatusMessage> Widget = *WidgetPtr)
		{
			StatusWidgetsContainer->RemoveSlot(Widget.ToSharedRef());
		}
	}
	Widgets.Remove(Owner);
}

void SViewportStatusMessage::SetMessage(const FText& Message) const
{
	MessageBox->SetText(Message);
}
