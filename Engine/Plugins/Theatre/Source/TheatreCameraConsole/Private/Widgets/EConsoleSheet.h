// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Which sheet (if any) is currently open in the Camera Console's SCameraConsoleSheetHost. Kept as
// its own tiny header (rather than folded into SCameraConsoleSheetHost.h) so SCameraConsoleControlStack
// -- which needs to REQUEST a sheet open via a delegate, but not the sheet host's own class -- doesn't
// have to include that whole widget's header just for this enum.

#include "CoreMinimal.h"

enum class EConsoleSheet : uint8
{
	None,
	BodySensor,
	DeliveryAspect,
	Guides,
	Focus,     // Phase 3b
	Direction, // Phase 3b
	Shot,      // Phase 3b
	Advanced   // Phase 3b
};
