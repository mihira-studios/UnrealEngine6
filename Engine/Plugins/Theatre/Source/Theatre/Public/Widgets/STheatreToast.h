// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Animation/CurveSequence.h"

/**
 * Floating toast notification that fades in, holds, then fades out over a viewport overlay.
 * Call STheatreToast::Show() to display. The widget manages its own lifetime.
 */
class THEATRE_API STheatreToast : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreToast) {}
		SLATE_ARGUMENT(FText, Message)
		SLATE_ARGUMENT(float, Duration)
		SLATE_ARGUMENT(int32, FontSize)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static void Show(const FText& Message, float Duration = 5.0f, int32 FontSize = 12);
	static void UpdateMessage(const FText& NewMessage);

	/**
	 * The container toasts stack into, created on first call. A host mounts this and owns its
	 * placement: in Theatre.exe that is FTheatreEditorModule::MountToastOverlay, which wraps it and
	 * hands it to the chip dock's overlay bus like every other piece of viewport chrome.
	 *
	 * Calling this marks the host as mounted, so Show() will not also improvise the Level Editor
	 * fallback it uses when the plugin is loaded inside the stock editor.
	 */
	static TSharedRef<SWidget> GetOrCreateContainer();

	/** Drop the shared statics once a host has pulled the container back off its overlay stack.
	 *  Called from FTheatreEditorModule's chip-dock teardown, beside the other overlay resets. */
	static void Shutdown();

	void Restart();
	void SetMessageText(const FText& NewMessage);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	/** Stock-editor fallback: mount the container on the Level Editor viewport if no host has claimed
	 *  it yet. No-op (true) once one has. False if there is nothing to mount onto. */
	static bool EnsureHostMounted();

	float GetOpacity() const;
	float GetYOffset() const;

	static constexpr float FadeInDuration  = 0.4f;
	static constexpr float FadeOutDuration = 0.5f;

	FCurveSequence FadeSequence;
	float TotalDuration   = 5.0f;
	bool bSequenceStarted = false;
	bool bExpired         = false;

	TSharedPtr<STextBlock> MessageTextBlock;
};