// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Which Lens-pill field (if any) the floating SCameraLensScrubBar currently has open. Its own tiny
// header, same reasoning as EConsoleSheet.h: SCameraLensPill needs to REQUEST a field open via a
// delegate without including SCameraLensScrubBar's whole widget header.

#include "CoreMinimal.h"

enum class EConsoleLensField : uint8
{
	None,
	Focal,
	Stop,
	Focus
};
