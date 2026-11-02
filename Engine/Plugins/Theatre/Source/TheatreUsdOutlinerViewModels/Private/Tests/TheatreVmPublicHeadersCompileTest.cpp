// Fill out your copyright notice in the Description page of Project Settings.

// Header-hygiene compile test (migration step 1, AC5 — see
// .crew/design/03-migration-plan.md). Includes every public header of the
// TheatreUsdOutlinerViewModels module FIRST, before any other include, so each
// header must be self-contained (no reliance on includes leaked from other
// headers in this module).
//
// Honest limits of this test (see step-1 report):
// - The module builds with UseExplicitOrSharedPCHs, so UBT force-includes a shared
//   PCH ahead of these includes; a missing engine include could be masked by the
//   PCH. It therefore proves self-containment relative to the PCH baseline, not
//   absolute.
// - A same-module TU compiles with this module's full private dependency list
//   available, so it cannot literally prove "compiles against Core alone". That
//   claim rests on the include audit: the headers below include only
//   CoreMinimal.h, Templates/SharedPointer.h, and each other — no Engine,
//   CoreUObject, UsdWrappers, or pxr includes on the public surface.
//
// Widgets/TheatreUsdTreeViewItem.h (the transitional ITheatreUsdTreeViewItem tag
// interface) was removed at migration step 8: nothing in this module derived from
// it, so it was deleted rather than moved back to TheatreUsdOutliner (see
// .crew/design/03-migration-plan.md, step 8). Dropped from this list accordingly.
#include "TheatreVmTypes.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmBinding.h"
#include "TheatreTagRegistry.h"

#include <type_traits>

// Reference the contract types so the TU is not vacuous and drifts fail loudly.
static_assert(TheatreVm::InvalidNodeId == 0, "InvalidNodeId must be 0 (ADR-03)");
static_assert(sizeof(TheatreVm::FNodeId) == sizeof(uint64), "FNodeId is uint64 (R2/ADR-04)");
static_assert(static_cast<uint16>(TheatreVm::ENodeField::All) == 0xFFFF, "ENodeField::All per ADR-03");
static_assert(std::is_same_v<decltype(TheatreVm::FChange::Node), TheatreVm::FNodeId>, "FChange::Node is FNodeId");
static_assert(std::is_same_v<decltype(TheatreVm::FBatch::StageEpoch), uint64>, "FBatch::StageEpoch is uint64");
