// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// W0 (doc 75): golden capture of UTheatreWaypointTake::ComposePathRotation, for A6's Python faceOffset helper.
// MUST run (and its file be committed by the lead) before Waypoint is deleted (X1).
//
//   Theatre.Waypoint.CaptureGoldens [outpath]
//     default outpath: <Project>/Saved/Theatre/goldens/waypoint_face_offset_goldens.json
//
// HOW THE REAL FUNCTION IS REACHED (least invasive, no Waypoint code touched): ComposePathRotation is protected, but
// the public UTheatreWaypointTake::SampleRotationAtWaypoint resolves the path time with the curve's own
// GetWaypointTime and calls exactly it. A transient UTheatreWaypointTake (no shot, no stage, never saved) gets one
// section per row written into its protected `Sections` UPROPERTY through reflection - AddSection would need a shot,
// save the package and select the section in the timeline. The direction the function used is read back from the
// same take's public GetCurve()->EvaluateDirection at the same time, so every row records the exact input D.
// =====================================================================================

#include "TimelineObjects/TheatreWaypointTake.h"

#include "Animation/TheatreWaypointCurve.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StructUtils/InstancedStruct.h"
#include "TimelineObjects/TheatreSection.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreWaypointGoldens, Log, All);

namespace TheatreWaypointGoldens
{
	/** Quaternion angular distance A6 must match every row within (see the file header's "tolerance" block). */
	static constexpr double GToleranceDeg = 0.01;

	struct FRow
	{
		const TCHAR* Id;
		const TCHAR* Note;
		bool bAutoOrient;
		TArray<FVector> Points;      // UE world cm
		FRotator Offset;             // the section's RotationOffset (UE FRotator, degrees)
		int32 SampleWaypoint;        // SampleRotationAtWaypoint(.., WaypointIndex, ..): t = the curve's GetWaypointTime
	};

	/**
	 * The FIXED input table. Never edit a row in place once A6 is green - append new rows with new ids, so a golden
	 * file regenerated later still contains every row A6 was tested against.
	 */
	static TArray<FRow> BuildRows()
	{
		const FVector O(0.0, 0.0, 0.0);
		TArray<FRow> Rows;
		// ---- auto-orient OFF: the function returns false; the caller keeps the prim's current orientation.
		Rows.Add({ TEXT("off_plus_x"), TEXT("auto-orient off: no rotation, whatever the path"), false, { O, FVector(100, 0, 0) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("off_with_offset"), TEXT("auto-orient off: the offset is ignored too"), false, { O, FVector(100, 0, 0) }, FRotator(0, 90, 0), 0 });
		// ---- face-travel only (offset zero): FVector::Rotation of the travel direction.
		Rows.Add({ TEXT("ft_plus_x"), TEXT("travel +X: identity"), true, { O, FVector(100, 0, 0) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("ft_plus_y"), TEXT("travel +Y: yaw +90 (UE: +yaw turns +X toward +Y)"), true, { O, FVector(0, 100, 0) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("ft_minus_x"), TEXT("travel -X: yaw 180"), true, { O, FVector(-100, 0, 0) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("ft_minus_y"), TEXT("travel -Y: yaw -90"), true, { O, FVector(0, -100, 0) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("ft_diag_xy"), TEXT("travel (1,1,0): yaw 45"), true, { O, FVector(100, 100, 0) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("ft_ascend_45"), TEXT("travel (1,0,1): pitch +45 (UE: +pitch raises +X toward +Z), no roll"), true, { O, FVector(100, 0, 100) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("ft_descend_diag"), TEXT("travel (-1,2,-0.5): yaw and negative pitch together"), true, { O, FVector(-100, 200, -50) }, FRotator::ZeroRotator, 0 });
		// ---- non-trivial offsets, composed in the prim's OWN axes (path * offset).
		Rows.Add({ TEXT("off_yaw_p90"), TEXT("travel +X, offset yaw +90: the prim's local +X ends up along world +Y"), true, { O, FVector(100, 0, 0) }, FRotator(0, 90, 0), 0 });
		Rows.Add({ TEXT("off_yaw_m90"), TEXT("travel +X, offset yaw -90"), true, { O, FVector(100, 0, 0) }, FRotator(0, -90, 0), 0 });
		Rows.Add({ TEXT("off_yaw_270"), TEXT("offset yaw 270: same rotation as yaw -90 (output is normalised)"), true, { O, FVector(100, 0, 0) }, FRotator(0, 270, 0), 0 });
		Rows.Add({ TEXT("off_yaw_p90_travel_y"), TEXT("travel +Y, offset yaw +90: yaw 180"), true, { O, FVector(0, 100, 0) }, FRotator(0, 90, 0), 0 });
		Rows.Add({ TEXT("off_roll_p90"), TEXT("travel +X, offset roll +90 (e.g. a Y-up modelled asset)"), true, { O, FVector(100, 0, 0) }, FRotator(0, 0, 90), 0 });
		Rows.Add({ TEXT("off_pitch_m90"), TEXT("travel +X, offset pitch -90"), true, { O, FVector(100, 0, 0) }, FRotator(-90, 0, 0), 0 });
		Rows.Add({ TEXT("local_vs_world_ascend_yaw90"), TEXT("travel (1,0,1) + offset yaw 90: LOCAL composition - NOT pitch 45 / yaw 90 added component-wise"), true, { O, FVector(100, 0, 100) }, FRotator(0, 90, 0), 0 });
		Rows.Add({ TEXT("generic_all_axes"), TEXT("travel (1,1,0.5), offset pitch 10 yaw 30 roll 45"), true, { O, FVector(100, 100, 50) }, FRotator(10, 30, 45), 0 });
		Rows.Add({ TEXT("generic_negative"), TEXT("travel (-2,-1,0.3), offset pitch -25 yaw -140 roll 170"), true, { O, FVector(-200, -100, 30) }, FRotator(-25, -140, 170), 0 });
		// ---- vertical travel (FVector::Rotation gives pitch +-90, yaw 0: the gimbal case - compare quaternions/axes).
		Rows.Add({ TEXT("vertical_up"), TEXT("travel straight up (0,0,1): pitch 90, yaw 0, roll 0"), true, { O, FVector(0, 0, 100) }, FRotator::ZeroRotator, 0 });
		Rows.Add({ TEXT("vertical_up_offset_yaw90"), TEXT("travel straight up, offset yaw 90"), true, { O, FVector(0, 0, 100) }, FRotator(0, 90, 0), 0 });
		Rows.Add({ TEXT("vertical_down_offset_roll30"), TEXT("travel straight down (0,0,-1), offset roll 30"), true, { O, FVector(0, 0, -100) }, FRotator(0, 0, 30), 0 });
		// ---- curved path: the direction is the spline tangent at the sample time, recorded as `direction`.
		Rows.Add({ TEXT("curve_tangent_mid"), TEXT("3-waypoint bend, sampled at waypoint 1 (departure tangent), offset yaw 90"), true, { O, FVector(300, 0, 0), FVector(300, 300, 50) }, FRotator(0, 90, 0), 1 });
		Rows.Add({ TEXT("curve_tangent_end"), TEXT("same bend, sampled at the last waypoint (t = duration: end tangent)"), true, { O, FVector(300, 0, 0), FVector(300, 300, 50) }, FRotator(0, 90, 0), 2 });
		// ---- degenerate: nothing to face along -> false (prim keeps its orientation).
		Rows.Add({ TEXT("degenerate_coincident"), TEXT("two waypoints on top of each other: zero direction -> no rotation"), true, { FVector(50, 50, 0), FVector(50, 50, 0) }, FRotator(0, 45, 0), 0 });
		Rows.Add({ TEXT("degenerate_single"), TEXT("a single waypoint: no segment -> no rotation"), true, { FVector(50, 50, 0) }, FRotator(0, 45, 0), 0 });
		return Rows;
	}

	static TArray<TSharedPtr<FJsonValue>> Vec(const FVector& V)
	{
		return { MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z) };
	}

	static TSharedRef<FJsonObject> Rot(const FRotator& R)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("pitch"), R.Pitch);
		O->SetNumberField(TEXT("yaw"), R.Yaw);
		O->SetNumberField(TEXT("roll"), R.Roll);
		return O;
	}

	static TSharedRef<FJsonObject> Quat(const FQuat& Q)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("x"), Q.X);
		O->SetNumberField(TEXT("y"), Q.Y);
		O->SetNumberField(TEXT("z"), Q.Z);
		O->SetNumberField(TEXT("w"), Q.W);
		return O;
	}

	/** Where the prim's local axes point in UE world: handedness-free, the comparison A6 should prefer. */
	static TSharedRef<FJsonObject> Axes(const FQuat& Q)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetArrayField(TEXT("forward"), Vec(Q.RotateVector(FVector::ForwardVector)));
		O->SetArrayField(TEXT("right"), Vec(Q.RotateVector(FVector::RightVector)));
		O->SetArrayField(TEXT("up"), Vec(Q.RotateVector(FVector::UpVector)));
		return O;
	}

	static TSharedRef<FJsonObject> Header()
	{
		const TSharedRef<FJsonObject> H = MakeShared<FJsonObject>();
		H->SetStringField(TEXT("function"), TEXT("UTheatreWaypointTake::ComposePathRotation (TheatreWaypointTake.h:171, .cpp:495-520), via the public SampleRotationAtWaypoint"));
		H->SetStringField(TEXT("purpose"), TEXT("doc 75 W0 -> A6: golden vectors for theatre_py's faceOffset helper (UE rotator -> rotation in the prim's USD-native local frame, composed after faceTravel). Must exist before Waypoint is deleted (X1)."));
		TArray<TSharedPtr<FJsonValue>> Semantics;
		for (const TCHAR* Line : {
			TEXT("Frame: UE world - left-handed, X forward, Y right, Z up. Positions in cm; directions are unit vectors; angles in degrees."),
			TEXT("direction D = FTheatreWaypointCurve::EvaluateDirection(t): the unit tangent of the centripetal Catmull-Rom waypoint spline at path time t (central difference on its arc-length table). t = GetWaypointTime(i) = the time the prim LEAVES waypoint i (its arrival time for the last waypoint)."),
			TEXT("If the section's bAutoOrient is false, or D is nearly zero (single waypoint, coincident waypoints), the function returns false and writes nothing: the caller keeps the prim's current orientation. Rows with returns=false carry no output."),
			TEXT("face_travel = FVector::Rotation(D): yaw = atan2(Dy, Dx), pitch = atan2(Dz, sqrt(Dx^2 + Dy^2)), roll = 0. It points the prim's local +X along D and keeps local +Y horizontal."),
			TEXT("output = FRotator( FQuat(face_travel) * FQuat(offset) ). UE quaternion product A*B applies B first: the offset is applied in the prim's OWN local frame (intrinsic), then face_travel. For a local vector v: world(v) = face_travel_quat.Rotate( offset_quat.Rotate(v) ). Never component-wise addition of rotators (see row local_vs_world_ascend_yaw90)."),
			TEXT("FRotator -> FQuat is UE's own conversion (FRotator::Quaternion). Sign senses, read off the rows: +yaw turns +X toward +Y (ft_plus_y); +pitch raises +X toward +Z (ft_ascend_45); roll per off_roll_p90's axes."),
			TEXT("output_rotator is UE-normalised (FRotator(FQuat)): pitch in [-90, 90], yaw and roll in (-180, 180]. Near pitch +-90 (vertical rows) the rotator split is not unique: compare quaternions or axes there, never rotators."),
			TEXT("axes_world = where the prim's local +X (forward), +Y (right), +Z (up) point in UE world after the output rotation. Handedness-free: the recommended comparison for A6, after converting its USD-native result back to UE."),
			})
		{
			Semantics.Add(MakeShared<FJsonValueString>(Line));
		}
		H->SetArrayField(TEXT("frame_semantics"), Semantics);
		const TSharedRef<FJsonObject> Units = MakeShared<FJsonObject>();
		Units->SetStringField(TEXT("points"), TEXT("cm, UE world"));
		Units->SetStringField(TEXT("direction"), TEXT("unit vector, UE world"));
		Units->SetStringField(TEXT("angles"), TEXT("degrees"));
		Units->SetStringField(TEXT("quaternion"), TEXT("x, y, z, w (UE FQuat order); q and -q are the same rotation"));
		H->SetObjectField(TEXT("units"), Units);
		const TSharedRef<FJsonObject> Tolerance = MakeShared<FJsonObject>();
		Tolerance->SetNumberField(TEXT("quat_angular_distance_deg"), GToleranceDeg);
		Tolerance->SetStringField(TEXT("how"), TEXT("Per row with returns=true: feed A6 the recorded `direction` (not a re-derived spline) and `offset`; convert its result back to UE; the angle between it and output_quat (2*acos(|dot|), sign-insensitive) must be <= quat_angular_distance_deg. Equivalent: each axes_world vector within ~1.7e-4 (chord of 0.01 deg). Rows with returns=false: A6's caller must leave the orientation untouched."));
		Tolerance->SetStringField(TEXT("why"), TEXT("Inputs and outputs are UE doubles; 0.01 deg leaves room for one float32 hop (e.g. a Gf.Quatf) on the Python side and is still far below anything visible."));
		H->SetObjectField(TEXT("tolerance"), Tolerance);
		H->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString());
		H->SetStringField(TEXT("captured_at"), FDateTime::UtcNow().ToIso8601());
		H->SetStringField(TEXT("rule"), TEXT("Rows are append-only: never change a row in place once A6 is green; add new ids instead."));
		return H;
	}

	static void CaptureCommand(const TArray<FString>& Args)
	{
		const FString OutPath = Args.Num() > 0
			? FPaths::ConvertRelativePathToFull(Args[0])
			: FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Theatre"), TEXT("goldens"), TEXT("waypoint_face_offset_goldens.json")));

		FArrayProperty* SectionsProp = FindFProperty<FArrayProperty>(UTheatreWaypointTake::StaticClass(), TEXT("Sections"));
		const FStructProperty* InnerProp = SectionsProp ? CastField<FStructProperty>(SectionsProp->Inner) : nullptr;
		if (!InnerProp || InnerProp->Struct != FInstancedStruct::StaticStruct())
		{
			UE_LOG(LogTheatreWaypointGoldens, Error, TEXT("Theatre.Waypoint.CaptureGoldens: UTheatreWaypointTake::Sections is not a TArray<TInstancedStruct<...>> UPROPERTY any more - nothing written."));
			return;
		}

		const TArray<FRow> Rows = BuildRows();
		UTheatreWaypointTake* Take = NewObject<UTheatreWaypointTake>(GetTransientPackage(), NAME_None, RF_Transient);
		TArray<TInstancedStruct<FTheatreWaypointSection>>& Sections =
			*SectionsProp->ContainerPtrToValuePtr<TArray<TInstancedStruct<FTheatreWaypointSection>>>(Take);
		for (const FRow& Row : Rows)
		{
			TInstancedStruct<FTheatreWaypointSection>& Instanced = Sections.Add_GetRef(TInstancedStruct<FTheatreWaypointSection>::Make());
			FTheatreWaypointSection& Section = *Instanced.GetMutablePtr();
			Section.SectionId = FGuid::NewGuid(); // the take's curve cache is keyed by SectionId
			Section.Name = FName(Row.Id);
			Section.bAutoOrient = Row.bAutoOrient;
			Section.RotationOffset = Row.Offset;
			for (const FVector& Point : Row.Points)
			{
				FTheatreWaypoint Waypoint;
				Waypoint.Location = Point;
				Waypoint.TravelTimeToNext = 1.f;
				Waypoint.WaitTime = 0.f;
				Section.Waypoints.Add(Waypoint);
			}
		}

		TArray<TSharedPtr<FJsonValue>> RowValues;
		int32 NumRotations = 0;
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
		{
			const FRow& Row = Rows[Index];
			FRotator Out = FRotator::ZeroRotator;
			const bool bReturned = Take->SampleRotationAtWaypoint(Index, Row.SampleWaypoint, Out);

			const FTheatreWaypointCurve* Curve = Take->GetCurve(Index);
			const float Time = Curve ? Curve->GetWaypointTime(Row.SampleWaypoint) : 0.f;
			const FVector Direction = Curve ? Curve->EvaluateDirection(Time) : FVector::ZeroVector;

			const TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
			R->SetStringField(TEXT("id"), Row.Id);
			R->SetStringField(TEXT("note"), Row.Note);
			const TSharedRef<FJsonObject> In = MakeShared<FJsonObject>();
			In->SetBoolField(TEXT("auto_orient"), Row.bAutoOrient);
			TArray<TSharedPtr<FJsonValue>> Points;
			for (const FVector& P : Row.Points)
			{
				Points.Add(MakeShared<FJsonValueArray>(Vec(P)));
			}
			In->SetArrayField(TEXT("waypoints_cm"), Points);
			In->SetStringField(TEXT("timing"), TEXT("TravelTimeToNext 1.0 s, WaitTime 0.0 s on every waypoint"));
			In->SetNumberField(TEXT("sample_waypoint"), Row.SampleWaypoint);
			In->SetNumberField(TEXT("sample_time_s"), Time);
			In->SetObjectField(TEXT("offset"), Rot(Row.Offset));
			In->SetObjectField(TEXT("offset_quat"), Quat(Row.Offset.Quaternion()));
			In->SetArrayField(TEXT("direction"), Vec(Direction));
			R->SetObjectField(TEXT("input"), In);
			R->SetBoolField(TEXT("returns"), bReturned);
			if (bReturned)
			{
				++NumRotations;
				const FRotator FaceTravel = Direction.Rotation();
				const FQuat OutQuat = Out.Quaternion();
				const TSharedRef<FJsonObject> Res = MakeShared<FJsonObject>();
				Res->SetObjectField(TEXT("face_travel_rotator"), Rot(FaceTravel));
				Res->SetObjectField(TEXT("face_travel_quat"), Quat(FaceTravel.Quaternion()));
				Res->SetObjectField(TEXT("output_rotator"), Rot(Out));
				Res->SetObjectField(TEXT("output_quat"), Quat(OutQuat));
				Res->SetObjectField(TEXT("axes_world"), Axes(OutQuat));
				R->SetObjectField(TEXT("output"), Res);
			}
			else
			{
				R->SetField(TEXT("output"), MakeShared<FJsonValueNull>());
			}
			RowValues.Add(MakeShared<FJsonValueObject>(R));
		}
		Take->MarkAsGarbage();

		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("schema"), TEXT("theatre.waypoint_face_offset_goldens/1"));
		Root->SetObjectField(TEXT("header"), Header());
		Root->SetArrayField(TEXT("rows"), RowValues);

		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		if (!FJsonSerializer::Serialize(Root, Writer))
		{
			UE_LOG(LogTheatreWaypointGoldens, Error, TEXT("Theatre.Waypoint.CaptureGoldens: JSON serialisation failed - nothing written."));
			return;
		}
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutPath), /*Tree=*/true);
		if (!FFileHelper::SaveStringToFile(Text, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogTheatreWaypointGoldens, Error, TEXT("Theatre.Waypoint.CaptureGoldens: could not write %s"), *OutPath);
			return;
		}
		UE_LOG(LogTheatreWaypointGoldens, Log, TEXT("=== WAYPOINT GOLDENS: %d rows (%d with a rotation, %d returning false) -> %s ==="),
			Rows.Num(), NumRotations, Rows.Num() - NumRotations, *OutPath);
	}

	static FAutoConsoleCommand GCaptureGoldensCmd(
		TEXT("Theatre.Waypoint.CaptureGoldens"),
		TEXT("W0 (doc 75): evaluate UTheatreWaypointTake::ComposePathRotation over a fixed input table and write the JSON golden file A6 tests faceOffset against. ")
		TEXT("Usage: Theatre.Waypoint.CaptureGoldens [outpath]  (default <Project>/Saved/Theatre/goldens/waypoint_face_offset_goldens.json). Touches no shot, stage or package."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&CaptureCommand));
}
