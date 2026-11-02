// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingDock.h"

#include "STheatreBlockingTray.h"
#include "TheatreBlockingBakeController.h"
#include "Blocking/TheatreBlockingMode.h"

#include "Widgets/SCameraConsoleTimelineBar.h"
#include "Widgets/STheatreToast.h"

#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingDock"

void STheatreBlockingDock::Construct(const FArguments& /*InArgs*/)
{
	// Doc 92: the bar's rows and Play belong to the controller; it lives exactly as long as this widget (the lambdas hold it).
	const TSharedRef<FTheatreBlockingBakeController> Controller = MakeShared<FTheatreBlockingBakeController>();

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreBlockingTray)
		]

		// The promoted timeline bar. Console-identical defaults except Record, Play, the rows and the transport lock (see the class
		// comment). Its own Hide/Show toggle works as in Camera mode (expanded by default).
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 4.f, 0.f, 0.f))
		[
			SNew(SCameraConsoleTimelineBar)
			// No take crumb: no CrumbPrimPath here (the tray switches takes), and its sheet on an empty prim crashed the beta.
			.bShowTakeCrumb(false)
			// Doc 92 P4: the Record glyph shows while the bar's Record batch writes.
			.bIsRecording_Lambda([Controller]() { return Controller->IsRecording(); })
			// Doc 92 P1: one row per cast member, each with the take the tray shows (a single neutral "Cast" row for an empty cast).
			.Rows_Lambda([Controller]() { return Controller->BuildRows(); })
			// Doc 92 P2 / P3: Play simulates every dirty cast take first (one batch, Esc cancels), then plays; all clean = Play as before.
			.OnPlayClicked_Lambda([Controller]() { return Controller->HandlePlayClicked(); })
			// Doc 92 P3: the batch's status line and overall progress in the bar's header.
			.StatusText_Lambda([Controller]() { return Controller->GetStatusText(); })
			.Progress_Lambda([Controller]() { return Controller->GetProgress(); })
			// A bake / simulation / batch owns the clock: no Rewind / Play / Stop / ruler scrub while one runs.
			.bTransportLocked_Lambda([]() { return FTheatreBlockingBakeController::IsTransportLocked(); })
			.OnRecordClicked_Lambda([]()
			{
				// Record = write every dirty cast take (doc 92 P4): FTheatreBlockingBakeController binds the mode's OnRecordRequested. Never
				// falls through to the Camera Console's camera-take recording.
				FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
				if (Mode && Mode->OnRecordRequested.IsBound())
				{
					Mode->OnRecordRequested.Execute();
				}
				else
				{
					STheatreToast::Show(LOCTEXT("RecordUnavailable", "Record is unavailable: choreoGRAPH's bar controller is not running."));
				}
				return FReply::Handled();
			})
		]
	];
}

#undef LOCTEXT_NAMESPACE
