// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreGenAnimSettings - Phase F persistent solver settings (doc 55 section 7, PF8/PF9).
//
// A UDeveloperSettings CDO (Config=Theatre, DefaultConfig, same hierarchy as UTheatreStageSettings)
// whose CPF_Config properties carry meta=(ConsoleVariable="Theatre.Nav....") and push their values
// INTO the existing Theatre.Nav.*/Theatre.Corner.* CVars at ECVF_SetByProjectSetting, via the
// engine's own UDeveloperSettings::ExportValuesToConsoleVariables (one property at a time - see
// ApplyToConsoleVariables's .cpp comment). This class adds NO CVar, changes NO CVar default, and
// does not touch ComputeSolverFingerprint: the fingerprint prints each CVar's CURRENT value
// (Name=Var->GetString()) regardless of who set it, so pushing the settings' values in at module
// startup reproduces exactly the CVar state genAnim_ab484029 was baked with (doc 55 F-3/PF9).
//
// UE's own CVar priority system is what makes an "explicit session override" safe: IConsoleVariable
// ::Set(Value, SetBy) only actually applies when SetBy is >= the CVar's current SetBy
// (HAL/IConsoleManager.h's ECVF_SetByMask ordering). A console-typed value (ECVF_SetByConsole,
// near the top of that ordering) is therefore NEVER clobbered by ExportValuesToConsoleVariables's
// ECVF_SetByProjectSetting write - this class does not need to check-and-skip; it only needs to
// report, for TheatreGenAnim.Settings.Dump, whether that is what happened (GetConsoleVariableSetByName).
// =====================================================================================

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"

#include "TheatreGenAnimSettings.generated.h"

UCLASS(Config=Theatre, DefaultConfig, DisplayName = "Theatre GenAnim & Navigation")
class THEATRE_API UTheatreGenAnimSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UTheatreGenAnimSettings& Get()
	{
		return *UTheatreGenAnimSettings::StaticClass()->GetDefaultObject<UTheatreGenAnimSettings>();
	}

	virtual FName GetCategoryName() const override final { return TEXT("Theatre"); }

	/**
	 * Pushes every CPF_Config property carrying meta=(ConsoleVariable=...) into its named CVar at
	 * ECVF_SetByProjectSetting, one property at a time (UDeveloperSettings::ExportValuesToConsoleVariables
	 * only ever touches the single FProperty it is handed - see DeveloperSettings.cpp; there is no
	 * "export everything" overload, so this iterates the class's own FProperty list itself).
	 * Returns the number of migrated CVars NOT found (should be 0; each miss is also logged as an error -
	 * it means a CVar this class expects to exist was renamed or its owning module did not load).
	 * WITH_EDITOR only, like the engine call it wraps.
	 */
	int32 ApplyToConsoleVariables();

	/** Theatre.GenAnim.Settings.Reapply's body: force every migrated CVar to this settings object's current
	 *  value at ECVF_SetByConsole (the drop-an-override escape hatch, doc 55 section 7.2) rather than
	 *  ECVF_SetByProjectSetting - ApplyToConsoleVariables would be a no-op against an existing higher-priority
	 *  override, which is exactly the case this exists to undo. Returns the number of CVars actually set. */
	int32 ReapplyAsConsoleOverride();

	/** ProximityWarnCm >= 0 ? that : 2 * the EFFECTIVE (current) Theatre.Nav.AgentRadiusCm CVar value. */
	float GetEffectiveProximityWarnCm() const;

	/** Theatre.GenAnim.Settings.Dump's body and the baker's per-bake settings dump share this: for every
	 *  migrated CVar, the effective GetString(), the setting's own value, and source=setting|default|
	 *  override(<SetBy>) (from GetFlags() & ECVF_SetByMask via GetConsoleVariableSetByName). Context is a
	 *  short label for the log line ("bake start", "console"). */
	void DumpToLog(const FString& Context) const;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

	// ---- Agent (doc 55 section 7.1; sentinel meanings preserved - see each CVar's own comment) ----

	UPROPERTY(EditAnywhere, Config, Category = "Agent", meta = (ConsoleVariable = "Theatre.Nav.AgentRadiusCm",
		ToolTip = "Theatre.Nav.AgentRadiusCm. Nav agent radius in cm. 0 on the CVar means unset; this setting's default (34) is the value genAnim_ab484029 was baked with."))
	float AgentRadiusCm = 34.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Agent", meta = (ConsoleVariable = "Theatre.Nav.AgentHeightCm",
		ToolTip = "Theatre.Nav.AgentHeightCm. Nav agent height in cm. 0 on the CVar means unset; this setting's default (180) is the value genAnim_ab484029 was baked with (NOT BaseEngine.ini's 144 - see doc 55 section 7.1)."))
	float AgentHeightCm = 180.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Agent", meta = (ConsoleVariable = "Theatre.Nav.AgentMaxClimbCm",
		ToolTip = "Theatre.Nav.AgentMaxClimbCm. Nav agent max step-up in cm. -1 on the CVar means unset (0 is a legitimate value)."))
	float AgentMaxClimbCm = 35.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Agent", meta = (ConsoleVariable = "Theatre.Nav.AgentMaxSlopeDeg",
		ToolTip = "Theatre.Nav.AgentMaxSlopeDeg. Nav agent max walkable slope in degrees, [0,90). -1 on the CVar means unset."))
	float AgentMaxSlopeDeg = 44.0f;

	// ---- Navmesh ----

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.XYMarginCm"))
	float XYMarginCm = 500.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.ZBelowCm"))
	float ZBelowCm = 500.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.ZAboveCm"))
	float ZAboveCm = 500.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.ObbFallbackMaxExtentCm"))
	float ObbFallbackMaxExtentCm = 500.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.CellSizeCm"))
	float CellSizeCm = 10.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.CellHeightCm"))
	float CellHeightCm = 5.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.SurfaceFuseToleranceCm",
		ToolTip = "-1 derives from Theatre.Nav.AgentMaxClimbCm."))
	float SurfaceFuseToleranceCm = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.CoincidentSurfaceMerge"))
	bool bCoincidentSurfaceMerge = true;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.MarkAnchoredPruning"))
	bool bMarkAnchoredPruning = true;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.MedianFilterWalkableArea"))
	bool bMedianFilterWalkableArea = true;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.SnapExtentXYCm",
		ToolTip = "-1 derives as ceil(AgentRadiusCm / CellSizeCm) * CellSizeCm."))
	float SnapExtentXYCm = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.SnapExtentZCm",
		ToolTip = "-1 derives as AgentMaxClimbCm."))
	float SnapExtentZCm = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Navmesh", meta = (ConsoleVariable = "Theatre.Nav.IncludeCharacters"))
	bool bIncludeCharacters = false;

	// ---- Corner ----

	UPROPERTY(EditAnywhere, Config, Category = "Corner", meta = (ConsoleVariable = "Theatre.Nav.Corner.Round"))
	bool bCornerRound = true;

	UPROPERTY(EditAnywhere, Config, Category = "Corner", meta = (ConsoleVariable = "Theatre.Nav.Corner.MinRadiusCm"))
	float CornerMinRadiusCm = 50.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Corner", meta = (ConsoleVariable = "Theatre.Nav.Corner.LatAccelCmS2"))
	float CornerLatAccelCmS2 = 600.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Corner", meta = (ConsoleVariable = "Theatre.Nav.Corner.Enable"))
	bool bCornerSlowdown = true;

	UPROPERTY(EditAnywhere, Config, Category = "Corner", meta = (ConsoleVariable = "Theatre.Nav.Corner.MinAngleDeg"))
	float CornerMinAngleDeg = 20.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Corner", meta = (ConsoleVariable = "Theatre.Nav.Corner.SpeedScale"))
	float CornerSpeedScale = 1.0f;

	// ---- Gait ----

	UPROPERTY(EditAnywhere, Config, Category = "Gait", meta = (ConsoleVariable = "Theatre.Nav.Gait.Style", ClampMin = "0", ClampMax = "1",
		ToolTip = "0 = Neutral, 1 = Relaxed. Must match the pose-search databases the locomotion ABP actually selects."))
	int32 GaitStyle = 0;

	UPROPERTY(EditAnywhere, Config, Category = "Gait", meta = (ConsoleVariable = "Theatre.Nav.Gait.RunFromCmS"))
	float GaitRunFromCmS = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Gait", meta = (ConsoleVariable = "Theatre.Nav.Gait.SprintFromCmS"))
	float GaitSprintFromCmS = -1.0f;

	// ---- Ground ----

	UPROPERTY(EditAnywhere, Config, Category = "Ground", meta = (ConsoleVariable = "Theatre.Nav.GroundProbeUpCm"))
	float GroundProbeUpCm = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Ground", meta = (ConsoleVariable = "Theatre.Nav.GroundProbeDownCm"))
	float GroundProbeDownCm = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Ground", meta = (ConsoleVariable = "Theatre.Nav.GroundSnapDownRateCmS"))
	float GroundSnapDownRateCmS = 900.0f;

	// ---- Card (NOT CVar-backed; read directly by the Phase F card, doc 55 section 3.5) ----

	UPROPERTY(EditAnywhere, Config, Category = "Card", meta = (ToolTip = "Centre-distance proximity warning threshold, cm. -1 derives as 2 * the effective Theatre.Nav.AgentRadiusCm (capsules touching)."))
	float ProximityWarnCm = -1.0f;

	UPROPERTY(EditAnywhere, Config, Category = "Card")
	bool bShowOtherTakesByDefault = true;

	// ---- Route (choreoGRAPH; NOT CVar-backed, outside the solver fingerprint: it only changes a warning, never a bake) ----

	/** Doc 94 S7 (lead 2026-10-23): two characters whose Route takes play closer than this, centre to centre, get ONE warning per close stretch
	 *  (amber row on both characters' cards, a line in the viewport, a line in the Play / Record summary). 68 = two 34 cm agent radii, capsules
	 *  touching. <= 0 switches the check off. Never refuses a recording. */
	UPROPERTY(EditAnywhere, Config, Category = "Route", meta = (ClampMin = "0", ToolTip = "Route clearance warning distance, centre to centre, cm. 68 = capsules touching (2 x the 34 cm agent radius). 0 = off. A warning only: recording is never refused."))
	float RouteClearanceWarnCm = 68.0f;
};
