// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;
class SBorder;

/**
 * Minimal Set Design list of the open dressing proposal (brief 138; lead: a 0.5-day panel). One row per entry: name,
 * size (w x d x h cm), reason (trimmed, full text on the tooltip), status. Hovering a row highlights its ghost and the
 * ghost under the viewport cursor highlights its row. Accept / Reject; a registration line (state + message) with Retry
 * when the registration is partial or failed. Reads UTheatreDressingProposalService only.
 */
class STheatreDressingPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreDressingPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreDressingPanel() override;

private:
	void Rebuild();
	TSharedRef<SWidget> MakeRow(int32 Index);

	FText GetHeaderText() const;
	FText GetRegistrationText() const;
	EVisibility GetRegistrationVisibility() const;
	EVisibility GetRetryVisibility() const;
	bool CanAcceptOrReject() const;

	TSharedPtr<SVerticalBox> Rows;
	FDelegateHandle ViewChangedHandle;
};
