// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingDock.h"

#include "STheatreBlockingTray.h"
#include "Blocking/TheatreBlockingMode.h"

#include "Widgets/SCameraConsoleTimelineBar.h"
#include "Widgets/STheatreToast.h"

#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingDock"

void STheatreBlockingDock::Construct(const FArguments& /*InArgs*/)
{
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreBlockingTray)
		]

		// The promoted timeline bar. Console-identical defaults except Record (see the class comment). Its own
		// Hide/Show toggle works as in Camera mode (expanded by default).
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 4.f, 0.f, 0.f))
		[
			SNew(SCameraConsoleTimelineBar)
			.bIsRecording(false)
			// One neutral row until C5 supplies a row per cast member: with no Rows the bar would label its single row
			// "Camera/No Take" (its Camera Console wording). Empty PrimPath = no take lookup, clip lane stays hidden.
			.Rows_Lambda([]()
			{
				FTheatreTimelineBarRow Row;
				Row.Label = LOCTEXT("PlaceholderRowLabel", "Cast");
				return TArray<FTheatreTimelineBarRow>{ MoveTemp(Row) };
			})
			.OnRecordClicked_Lambda([]()
			{
				FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
				if (Mode && Mode->OnRecordRequested.IsBound())
				{
					Mode->OnRecordRequested.Execute();
				}
				else
				{
					// C5 binds this to Bake. Until then say so rather than leave a dead button, and never fall
					// through to the Camera Console's camera-take recording.
					STheatreToast::Show(LOCTEXT("RecordNotWired", "Record (Bake) is wired up with the Route tray (C5)."));
				}
				return FReply::Handled();
			})
		]
	];
}

#undef LOCTEXT_NAMESPACE
