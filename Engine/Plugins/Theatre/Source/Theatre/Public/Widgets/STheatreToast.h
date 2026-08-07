// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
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

	void Restart();
	void SetMessageText(const FText& NewMessage);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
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