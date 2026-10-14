// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingChatLine.h"

#include "Blocking/TheatreBlockingMode.h"
#include "FTheatreAppStyle.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/TheatreAgentChatLook.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingChatLine"

// Named, not anonymous: TheatreEditor builds in unity blobs, where every anonymous namespace in the blob is one and the
// same, so generic names in one would collide with another file's.
namespace TheatreBlockingChat
{
	enum class ERole : uint8
	{
		User,
		Agent,
	};

	struct FEntry
	{
		ERole Role = ERole::User;
		FString Text;
	};

	/** The history store: one per editor session, for the shot it was written on (see the class comment). */
	struct FStore
	{
		FString ShotKey;
		TArray<FEntry> Entries;
		/** Fired after Entries changes (an append, or the clear on a shot change). The conversation view listens. */
		FSimpleMulticastDelegate OnChanged;
		/** The one chat window, while it is open. */
		TWeakPtr<SWindow> Window;
		/** choreoGRAPH's OnExiting, bound while the window is open: it closes the window (a shot change exits the mode). */
		FDelegateHandle ExitingHandle;
	};

	FStore& Store()
	{
		static FStore Instance;
		return Instance;
	}

	/** Scene root + shot id of the current shot (the same pair every Blocking Python call uses); empty = no shot. */
	FString CurrentShotKey()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			return FString();
		}
		FString StagePath, ShotId, Error;
		if (TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, Error))
		{
			FString Full = FPaths::ConvertRelativePathToFull(StagePath);
			FPaths::NormalizeFilename(Full);
			return Full.ToLower() + TEXT("|") + ShotId;
		}
		return Shot->GetPathName();
	}

	/** Clears the history when it was written on another shot. True when it was cleared. */
	bool SyncStoreToCurrentShot()
	{
		FStore& S = Store();
		const FString Key = CurrentShotKey();
		if (Key == S.ShotKey)
		{
			return false;
		}
		S.ShotKey = Key;
		S.Entries.Reset();
		S.OnChanged.Broadcast();
		return true;
	}

	/**
	 * Chat window client size. Wider than the ~460 first asked for, because both rows have a hard floor: the pill is
	 * 466 wide at its narrowest (card padding 16 + badge 42 + input gaps 16 + input padding 24 + InputMinWidth 280 +
	 * Send 88), and a full-width bubble is 470 (padding 20 + icon 22 + gap 8 + BubbleMaxTextWidth 420). Plus the panel's
	 * own 24 of padding and the scrollbar, 520 is the narrowest width at which neither is clipped - so it is also the
	 * minimum the window can be resized to.
	 */
	constexpr float ChatWindowWidth = 520.f;
	constexpr float ChatWindowHeight = 380.f;
	constexpr float ChatWindowMinHeight = 240.f;

	/** Gap between the conversation and the chat line - the viewport chat's gap between its transcript and its pill. */
	constexpr float ChatLineGap = 8.f;

	/** Drop the store's hold on the window and stop listening for choreoGRAPH's exit. Safe inside OnExiting's broadcast. */
	void ForgetWindow()
	{
		FStore& S = Store();
		S.Window.Reset();
		if (S.ExitingHandle.IsValid())
		{
			if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
			{
				Mode->OnExiting.Remove(S.ExitingHandle);
			}
			S.ExitingHandle.Reset();
		}
	}
}

/**
 * The window's conversation: the viewport chat's transcript, row for row - the same bubbles, icon plates, wrap width
 * and row spacing (all TheatreAgentChatLook). Rebuilds on every store change, so it follows the conversation live, and
 * scrolls to the newest message each time.
 */
class STheatreBlockingChatConversation : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingChatConversation) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& /*InArgs*/)
	{
		namespace Look = TheatreAgentChatLook;

		BubbleBrush = Look::MakeBubbleBrush();
		AgentIconPlateBrush = Look::MakeAgentIconPlateBrush();
		UserIconPlateBrush = Look::MakeUserIconPlateBrush();

		ChildSlot
		[
			SAssignNew(Scroller, SScrollBox)
		];

		ChangedHandle = TheatreBlockingChat::Store().OnChanged.AddSP(this, &STheatreBlockingChatConversation::Rebuild);
		Rebuild();
	}

	virtual ~STheatreBlockingChatConversation() override
	{
		TheatreBlockingChat::Store().OnChanged.Remove(ChangedHandle);
	}

private:
	void Rebuild()
	{
		namespace Look = TheatreAgentChatLook;

		if (!Scroller.IsValid())
		{
			return;
		}
		Scroller->ClearChildren();

		const TArray<TheatreBlockingChat::FEntry>& Entries = TheatreBlockingChat::Store().Entries;
		if (Entries.Num() == 0)
		{
			// Empty shot: say what the window is for, in the activity-line treatment so it does not read as a message.
			Scroller->AddSlot()
			.Padding(Look::TranscriptRowPadding)
			[
				Look::MakeActivityLine(LOCTEXT("EmptyHistory", "Nothing said in this shot yet. Tell choreoGRAPH what the cast should do, e.g. \"Bro walks to the door, waits two seconds facing Paler, then runs to the car.\"").ToString())
			];
			return;
		}

		for (const TheatreBlockingChat::FEntry& Entry : Entries)
		{
			const bool bIsUser = Entry.Role == TheatreBlockingChat::ERole::User;
			Scroller->AddSlot()
			.Padding(Look::TranscriptRowPadding)
			[
				Look::MakeBubbleRow(bIsUser, &BubbleBrush, bIsUser ? &UserIconPlateBrush : &AgentIconPlateBrush,
					Look::MakeBubbleText(Entry.Text))
			];
		}
		Scroller->ScrollToEnd();
	}

	TSharedPtr<SScrollBox> Scroller;
	FDelegateHandle ChangedHandle;

	FSlateBrush BubbleBrush;
	FSlateBrush AgentIconPlateBrush;
	FSlateBrush UserIconPlateBrush;
};

/**
 * The whole window body: one transcript-surface panel (the viewport chat's ChatBox tone and padding, square here
 * because it fills the window) with the conversation filling it and the chat line pinned at the bottom.
 */
class STheatreBlockingChatWindowBody : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingChatWindowBody) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& /*InArgs*/)
	{
		namespace Look = TheatreAgentChatLook;

		PanelBrush = FTheatreAppStyle::MakeRoundedBrush(Look::Surface(), 0.f);

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(&PanelBrush)
			.Padding(FMargin(12.f, 10.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(STheatreBlockingChatConversation)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, TheatreBlockingChat::ChatLineGap, 0.f, 0.f))
				[
					SAssignNew(Line, STheatreBlockingChatLine)
				]
			]
		];
	}

	TSharedPtr<SWidget> GetInputWidget() const
	{
		return Line.IsValid() ? Line->GetInputWidget() : nullptr;
	}

private:
	TSharedPtr<STheatreBlockingChatLine> Line;
	FSlateBrush PanelBrush;
};

// --- The window ------------------------------------------------------------------------------------------------------

void FTheatreBlockingChatWindow::OpenOrFocus()
{
	TheatreBlockingChat::SyncStoreToCurrentShot();

	TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();
	if (const TSharedPtr<SWindow> Existing = S.Window.Pin())
	{
		if (Existing->IsWindowMinimized())
		{
			Existing->Restore();
		}
		Existing->BringToFront(/*bForce*/ true);
		return;
	}

	TSharedRef<STheatreBlockingChatWindowBody> Body = SNew(STheatreBlockingChatWindowBody);

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("ChatWindowTitle", "choreoGRAPH agent"))
		.ClientSize(FVector2D(TheatreBlockingChat::ChatWindowWidth, TheatreBlockingChat::ChatWindowHeight))
		.MinWidth(TheatreBlockingChat::ChatWindowWidth)
		.MinHeight(TheatreBlockingChat::ChatWindowMinHeight)
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(true)
		.SupportsMinimize(true)
		[
			Body
		];

	// Every activation (first show, and each BringToFront from the tray button) lands the caret in the input.
	Window->SetWidgetToFocusOnActivate(Body->GetInputWidget());

	// Closed from its own chrome (or with the editor): forget it, so the next press opens a fresh one. Only if it is
	// still THE window - Close() has already forgotten it, and this callback runs a tick later, after which a newer
	// window may be the one the store holds.
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([](const TSharedRef<SWindow>& Closed)
	{
		if (TheatreBlockingChat::Store().Window.HasSameObject(&Closed.Get()))
		{
			TheatreBlockingChat::ForgetWindow();
		}
	}));

	// The window belongs to the shot, and a shot change exits choreoGRAPH - so exiting closes it.
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		S.ExitingHandle = Mode->OnExiting.AddStatic(&FTheatreBlockingChatWindow::Close);
	}

	// A native child of the editor's root window, so it stays above the editor instead of dropping behind it the moment
	// the user clicks back into the tray. Falls back to a plain top-level window (the log window's pattern).
	const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
	if (Root.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, Root.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
	S.Window = Window;
}

void FTheatreBlockingChatWindow::Close()
{
	const TSharedPtr<SWindow> Window = TheatreBlockingChat::Store().Window.Pin();
	TheatreBlockingChat::ForgetWindow();
	if (Window.IsValid())
	{
		// Destruction is deferred to Slate's next tick.
		Window->RequestDestroyWindow();
	}
}

// --- The chat line ---------------------------------------------------------------------------------------------------

void STheatreBlockingChatLine::Construct(const FArguments& /*InArgs*/)
{
	namespace Look = TheatreAgentChatLook;

	InputBgBrush = Look::MakeInputBrush();
	IconBadgeBrush = FTheatreAppStyle::MakeRoundedBrush(Look::IconBadgeFill(), Look::IconBadgeRadius);
	ActionButtonStyle = Look::MakeActionButtonStyle();

	// The pill, as STheatreViewportAgentChat builds it once open: the stadium card, the badge settled at the leading
	// edge, the input well, then Send. No collapse control - the badge here is a plain plate.
	ChildSlot
	[
		SNew(STheatreOverlayCard)
		.CornerRadius(Look::PillHeight * 0.5f)
		.Padding(FMargin(Look::PillPaddingH, Look::PillPaddingV))
		[
			SNew(SBox)
			.HeightOverride(Look::PillContentHeight)
			[
				SNew(SHorizontalBox)

				// Leading chat-icon badge.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(Look::BadgeSettledPadding)
				[
					SNew(SBox)
					.WidthOverride(Look::IconBadgeSize)
					.HeightOverride(Look::IconBadgeSize)
					[
						SNew(SBorder)
						.BorderImage(&IconBadgeBrush)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.f))
						[
							SNew(SImage)
							.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Chat"))
							.DesiredSizeOverride(FVector2D(Look::IconBadgeGlyph, Look::IconBadgeGlyph))
							.ColorAndOpacity(FSlateColor(Look::Accent()))
						]
					]
				]

				// Input well.
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				.Padding(Look::InputSlotPadding)
				[
					SNew(SBorder)
					.BorderImage(&InputBgBrush)
					.Padding(Look::InputPadding)
					[
						SNew(SBox)
						.MinDesiredWidth(Look::InputMinWidth)
						[
							SAssignNew(InputBox, SEditableText)
							.HintText(LOCTEXT("InputHint", "Direct the cast..."))
							.Font(Look::Font("Theatre.Font.Body"))
							.ColorAndOpacity(Look::TextPrimary())
							// Keep the caret here after Enter, so the next message can be typed straight away.
							.ClearKeyboardFocusOnCommit(false)
							.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitMethod)
							{
								if (CommitMethod == ETextCommit::OnEnter)
								{
									HandleSendClicked();
								}
							})
						]
					]
				]

				// Send.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.MinDesiredWidth(Look::ActionButtonMinWidth)
					[
						SNew(SButton)
						.ButtonStyle(&ActionButtonStyle)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.IsFocusable(false)
						.IsEnabled(this, &STheatreBlockingChatLine::IsSendEnabled)
						.OnClicked(this, &STheatreBlockingChatLine::HandleSendClicked)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("SendLabel", "Send"))
							.Font(Look::Font("Theatre.Font.Label"))
							.ColorAndOpacity(Look::TextPrimary())
						]
					]
				]
			]
		]
	];
}

TSharedPtr<SWidget> STheatreBlockingChatLine::GetInputWidget() const
{
	return InputBox;
}

bool STheatreBlockingChatLine::IsSendEnabled() const
{
	return InputBox.IsValid() && !InputBox->GetText().ToString().TrimStartAndEnd().IsEmpty();
}

FReply STheatreBlockingChatLine::HandleSendClicked()
{
	if (!IsSendEnabled())
	{
		return FReply::Handled();
	}
	const FString Prompt = InputBox->GetText().ToString().TrimStartAndEnd();
	InputBox->SetText(FText::GetEmpty());

	// A shot change since the last send clears the old shot's conversation first.
	TheatreBlockingChat::SyncStoreToCurrentShot();
	TheatreBlockingChat::Store().Entries.Add({TheatreBlockingChat::ERole::User, Prompt});
	SendToAgent(Prompt);
	TheatreBlockingChat::Store().OnChanged.Broadcast();
	return FReply::Handled();
}

void STheatreBlockingChatLine::SendToAgent(const FString& /*Prompt*/)
{
	// SEAM (see the header): a real send POSTs to the existing chat backend (Jeeves, ChatBackendUrl) with the choreoGRAPH
	// context attached - never to the choreoGRAPH agent directly. No agent backend exists for it yet.
	TheatreBlockingChat::Store().Entries.Add({TheatreBlockingChat::ERole::Agent, LOCTEXT("NoAgent", "No choreoGRAPH agent is connected yet.").ToString()});
}

#undef LOCTEXT_NAMESPACE
