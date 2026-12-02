// Copyright Mihira Visual Labs Pvt Ltd.

#include "SetDesign/TheatreDressingView.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreDressingViewParse
{
	FString Str(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		FString Out;
		if (Obj.IsValid())
		{
			const TSharedPtr<FJsonValue> V = Obj->TryGetField(Field);
			if (V.IsValid() && !V->IsNull())
			{
				V->TryGetString(Out);
			}
		}
		return Out;
	}

	double Num(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, double Default = 0.0)
	{
		double Out = Default;
		if (Obj.IsValid())
		{
			Obj->TryGetNumberField(Field, Out);
		}
		return Out;
	}

	TSharedPtr<FJsonObject> Object(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		const TSharedPtr<FJsonObject>* Out = nullptr;
		return (Obj.IsValid() && Obj->TryGetObjectField(Field, Out) && Out) ? *Out : nullptr;
	}

	const TArray<TSharedPtr<FJsonValue>>* Array(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Out = nullptr;
		return (Obj.IsValid() && Obj->TryGetArrayField(Field, Out)) ? Out : nullptr;
	}

	bool Vec3(const TSharedPtr<FJsonValue>& Value, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(A) || !A || A->Num() < 3)
		{
			return false;
		}
		double X = 0, Y = 0, Z = 0;
		if (!(*A)[0]->TryGetNumber(X) || !(*A)[1]->TryGetNumber(Y) || !(*A)[2]->TryGetNumber(Z))
		{
			return false;
		}
		Out = FVector(X, Y, Z);
		return true;
	}

	bool Vec3Field(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, FVector& Out)
	{
		return Obj.IsValid() && Vec3(Obj->TryGetField(Field), Out);
	}

	/** size_cm {w, d, h} -> (w, d, h). */
	bool SizeWdh(const TSharedPtr<FJsonObject>& Obj, FVector& Out)
	{
		if (!Obj.IsValid())
		{
			return false;
		}
		Out = FVector(Num(Obj, TEXT("w")), Num(Obj, TEXT("d")), Num(Obj, TEXT("h")));
		return true;
	}

	bool Quat4(const TSharedPtr<FJsonValue>& Value, FQuat& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(A) || !A || A->Num() < 4)
		{
			return false;
		}
		double V[4] = {0, 0, 0, 1};
		for (int32 I = 0; I < 4; ++I)
		{
			if (!(*A)[I]->TryGetNumber(V[I]))
			{
				return false;
			}
		}
		FQuat Q(V[0], V[1], V[2], V[3]);
		if (Q.SizeSquared() < 1e-12)
		{
			return false;
		}
		Q.Normalize();
		Out = Q;
		return true;
	}

	TSharedPtr<FJsonObject> ReadObject(const FString& Json, FString& OutError)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("not a JSON object: %s"), *Json.Left(200));
			return nullptr;
		}
		return Root;
	}

	void ParseEntry(const TSharedPtr<FJsonObject>& E, FTheatreDressingEntry& Out)
	{
		Out.EntryId = Str(E, TEXT("entry_id"));
		Out.DressingId = Str(E, TEXT("dressing_id"));
		Out.ItemKey = Str(E, TEXT("item_key"));
		Out.Name = Str(E, TEXT("name"));
		Out.Code = Str(E, TEXT("code"));
		Out.Kind = Str(E, TEXT("kind"));
		Out.Reason = Str(E, TEXT("reason"));
		Out.Category = Str(E, TEXT("category"));
		Out.Status = Str(E, TEXT("status"));
		{
			bool bFlag = false;
			Out.bInScript = E.IsValid() && E->TryGetBoolField(TEXT("in_script"), bFlag) && bFlag;	// null / absent = false
			bFlag = false;
			Out.bPublished = E.IsValid() && E->TryGetBoolField(TEXT("published"), bFlag) && bFlag;
		}
		Out.CatalogCategory = Str(E, TEXT("catalog_category")).TrimStartAndEnd();
		SizeWdh(Object(E, TEXT("size_cm")), Out.SizeCm);
		Vec3Field(E, TEXT("location_cm"), Out.LocationCm);
		Out.YawDeg = Num(E, TEXT("yaw_deg"));
		if (const TSharedPtr<FJsonObject> StandIn = Object(E, TEXT("stand_in")))
		{
			Out.StandInKind = Str(StandIn, TEXT("kind"));
			Out.StandInKitItem = Str(StandIn, TEXT("kit_item"));
			Out.StandInKitItemType = Str(StandIn, TEXT("kit_item_type"));
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Parts = Array(E, TEXT("parts")))
		{
			for (const TSharedPtr<FJsonValue>& PV : *Parts)
			{
				const TSharedPtr<FJsonObject>* PO = nullptr;
				if (!PV.IsValid() || !PV->TryGetObject(PO) || !PO)
				{
					continue;
				}
				FTheatreDressingPart Part;
				Part.KitItem = Str(*PO, TEXT("kit_item"));
				const FString Type = Str(*PO, TEXT("kit_item_type"));
				if (!Type.IsEmpty())
				{
					Part.KitItemType = Type;
				}
				Vec3Field(*PO, TEXT("center_cm"), Part.CenterCm);
				Vec3Field(*PO, TEXT("size_cm"), Part.SizeCm);
				Quat4((*PO)->TryGetField(TEXT("rotation_quat")), Part.Rotation);
				Out.Parts.Add(MoveTemp(Part));
			}
		}
		if (const TSharedPtr<FJsonObject> Box = Object(E, TEXT("box_cm")))
		{
			Out.bHasBox = Vec3Field(Box, TEXT("center"), Out.BoxCenterCm);
			Vec3Field(Box, TEXT("size"), Out.BoxSizeCm);
			Out.BoxYawDeg = Num(Box, TEXT("yaw_deg"));
		}
	}
}

namespace TheatreDressing
{
	using namespace TheatreDressingViewParse;

	bool ParseView(const FString& Json, FTheatreDressingView& Out, FString& OutError)
	{
		return ParseViewObject(ReadObject(Json, OutError), Out, OutError);
	}

	bool ParseRegistrationObject(const TSharedPtr<FJsonObject>& Obj, FTheatreDressingRegistration& Out)
	{
		Out = FTheatreDressingRegistration();
		if (!Obj.IsValid())
		{
			return false;
		}
		Out.bPresent = true;
		Out.State = Str(Obj, TEXT("state"));
		Out.RegistrationKey = Str(Obj, TEXT("registration_key"));
		Out.Message = Str(Obj, TEXT("message"));
		Out.ErrorCode = Str(Obj, TEXT("error_code"));
		if (const TArray<TSharedPtr<FJsonValue>>* Items = Array(Obj, TEXT("items")))
		{
			for (const TSharedPtr<FJsonValue>& IV : *Items)
			{
				const TSharedPtr<FJsonObject>* IO = nullptr;
				if (IV.IsValid() && IV->TryGetObject(IO) && IO)
				{
					FTheatreDressingRegistrationItem& Item = Out.Items.AddDefaulted_GetRef();
					Item.DressingId = Str(*IO, TEXT("dressing_id"));
					Item.Status = Str(*IO, TEXT("status"));
					Item.ErrorCode = Str(*IO, TEXT("error_code"));
					Item.Message = Str(*IO, TEXT("message"));
				}
			}
		}
		return true;
	}

	bool ParseViewObject(const TSharedPtr<FJsonObject>& Root, FTheatreDressingView& Out, FString& OutError)
	{
		Out = FTheatreDressingView();
		if (!Root.IsValid())
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("no view object");
			}
			return false;
		}
		Out.Format = Str(Root, TEXT("format"));
		if (!Out.Format.IsEmpty() && !Out.Format.StartsWith(TEXT("dressing_proposal_view/")))
		{
			OutError = FString::Printf(TEXT("unexpected view format '%s'"), *Out.Format);
			return false;
		}
		Out.StagePath = Str(Root, TEXT("stage_path"));
		Out.Sequence = Str(Root, TEXT("sequence"));
		Out.ProposalId = Str(Root, TEXT("proposal_id"));
		Out.Revision = static_cast<int32>(Num(Root, TEXT("revision")));
		Out.State = Str(Root, TEXT("state"));
		if (Out.State.IsEmpty())
		{
			Out.State = TEXT("NONE");
		}
		Out.Source = Str(Root, TEXT("source"));
		if (const TArray<TSharedPtr<FJsonValue>>* Entries = Array(Root, TEXT("entries")))
		{
			for (const TSharedPtr<FJsonValue>& EV : *Entries)
			{
				const TSharedPtr<FJsonObject>* EO = nullptr;
				if (EV.IsValid() && EV->TryGetObject(EO) && EO)
				{
					FTheatreDressingEntry Entry;
					ParseEntry(*EO, Entry);
					if (!Entry.EntryId.IsEmpty())
					{
						Out.Entries.Add(MoveTemp(Entry));
					}
				}
			}
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Warnings = Array(Root, TEXT("warnings")))
		{
			for (const TSharedPtr<FJsonValue>& W : *Warnings)
			{
				FString Text;
				if (W.IsValid() && W->TryGetString(Text))
				{
					Out.Warnings.Add(Text);
				}
				else if (const TSharedPtr<FJsonObject>* WO = nullptr; W.IsValid() && W->TryGetObject(WO) && WO)
				{
					// A structured warning: show its message (or code) as one line.
					const FString Msg = Str(*WO, TEXT("message"));
					Out.Warnings.Add(Msg.IsEmpty() ? Str(*WO, TEXT("code")) : Msg);
				}
			}
		}
		ParseRegistrationObject(Object(Root, TEXT("registration")), Out.Registration);
		Out.bValid = true;
		return true;
	}

	bool ParsePoll(const FString& Json, FTheatreDressingPoll& Out, FString& OutError)
	{
		Out = FTheatreDressingPoll();
		const TSharedPtr<FJsonObject> Root = ReadObject(Json, OutError);
		if (!Root.IsValid())
		{
			return false;
		}
		Out.State = Str(Root, TEXT("state"));
		Out.ProposalId = Str(Root, TEXT("proposal_id"));
		Out.Seconds = Num(Root, TEXT("seconds"));
		ParseRegistrationObject(Object(Root, TEXT("registration")), Out.Registration);
		return !Out.State.IsEmpty();
	}

	bool ParseKitMesh(const FString& Json, FTheatreKitMeshData& Out, FString& OutError)
	{
		Out = FTheatreKitMeshData();
		const TSharedPtr<FJsonObject> Root = ReadObject(Json, OutError);
		if (!Root.IsValid())
		{
			return false;
		}
		Out.KitItem = Str(Root, TEXT("kit_item"));
		if (const TArray<TSharedPtr<FJsonValue>>* Verts = Array(Root, TEXT("vertices_cm")))
		{
			Out.Vertices.Reserve(Verts->Num());
			for (const TSharedPtr<FJsonValue>& V : *Verts)
			{
				FVector P;
				if (!Vec3(V, P))
				{
					OutError = TEXT("a vertex is not [x, y, z]");
					return false;
				}
				Out.Vertices.Add(P);
			}
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Tris = Array(Root, TEXT("triangles")))
		{
			// Flat [i0, i1, i2, ...] per the contract; nested [[i0, i1, i2], ...] accepted too.
			for (const TSharedPtr<FJsonValue>& T : *Tris)
			{
				const TArray<TSharedPtr<FJsonValue>>* Triple = nullptr;
				if (T.IsValid() && T->TryGetArray(Triple) && Triple)
				{
					for (const TSharedPtr<FJsonValue>& I : *Triple)
					{
						Out.Triangles.Add(static_cast<int32>(I->AsNumber()));
					}
				}
				else
				{
					double I = -1;
					T->TryGetNumber(I);
					Out.Triangles.Add(static_cast<int32>(I));
				}
			}
		}
		if (Out.Vertices.Num() < 3 || Out.Triangles.Num() < 3 || Out.Triangles.Num() % 3 != 0)
		{
			OutError = FString::Printf(TEXT("%d vertices / %d triangle indices is not a mesh"), Out.Vertices.Num(), Out.Triangles.Num());
			return false;
		}
		for (const int32 I : Out.Triangles)
		{
			if (I < 0 || I >= Out.Vertices.Num())
			{
				OutError = FString::Printf(TEXT("triangle index %d out of range (%d vertices)"), I, Out.Vertices.Num());
				return false;
			}
		}
		// The authored bounds win (they are what Accept scales by); the vertices' own box is the fallback.
		FVector Min, Max;
		const TSharedPtr<FJsonObject> Bounds = Object(Root, TEXT("bounds_cm"));
		if (Bounds.IsValid() && Vec3Field(Bounds, TEXT("min"), Min) && Vec3Field(Bounds, TEXT("max"), Max))
		{
			Out.LocalBounds = FBox(Min, Max);
		}
		else
		{
			Out.LocalBounds = FBox(Out.Vertices);
		}
		return true;
	}

	FTransform FitPartTransform(const FBox& MeshLocalBounds, const FTheatreDressingPart& Part)
	{
		const FVector Extent = MeshLocalBounds.IsValid ? MeshLocalBounds.GetSize() : FVector(100.0);
		const FVector LocalCenter = MeshLocalBounds.IsValid ? MeshLocalBounds.GetCenter() : FVector::ZeroVector;
		FVector Scale;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			// A flat axis has nothing to stretch; scale 1 keeps the mesh valid (a zero scale breaks normals).
			Scale[Axis] = Extent[Axis] > 1e-3 ? FMath::Max(Part.SizeCm[Axis], 1e-3) / Extent[Axis] : 1.0;
		}
		const FQuat R = Part.Rotation.IsNormalized() ? Part.Rotation : Part.Rotation.GetNormalized();
		const FVector Translation = Part.CenterCm - R.RotateVector(Scale * LocalCenter);
		return FTransform(R, Translation, Scale);
	}

	FBox PartWorldBounds(const FTheatreDressingPart& Part)
	{
		const FVector Half = Part.SizeCm * 0.5;
		FBox Box(ForceInit);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Local((Corner & 1) ? Half.X : -Half.X, (Corner & 2) ? Half.Y : -Half.Y, (Corner & 4) ? Half.Z : -Half.Z);
			Box += Part.CenterCm + Part.Rotation.RotateVector(Local);
		}
		return Box;
	}

	bool RayHitsPart(const FVector& Origin, const FVector& Direction, const FTheatreDressingPart& Part, double& OutDistance)
	{
		const FVector Dir = Direction.GetSafeNormal();
		if (Dir.IsNearlyZero())
		{
			return false;
		}
		const FQuat Inv = Part.Rotation.Inverse();
		const FVector O = Inv.RotateVector(Origin - Part.CenterCm);
		const FVector D = Inv.RotateVector(Dir);
		double TMin = 0.0;
		double TMax = TNumericLimits<double>::Max();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Half = FMath::Max(Part.SizeCm[Axis] * 0.5, 0.25);
			if (FMath::Abs(D[Axis]) < 1e-12)
			{
				if (O[Axis] < -Half || O[Axis] > Half)
				{
					return false;
				}
				continue;
			}
			double T1 = (-Half - O[Axis]) / D[Axis];
			double T2 = (Half - O[Axis]) / D[Axis];
			if (T1 > T2)
			{
				Swap(T1, T2);
			}
			TMin = FMath::Max(TMin, T1);
			TMax = FMath::Min(TMax, T2);
			if (TMin > TMax)
			{
				return false;
			}
		}
		OutDistance = TMin;
		return true;
	}

	FString PickEntry(const FVector& Origin, const FVector& Direction, const TArray<FTheatreDressingEntry>& Entries)
	{
		FString Best;
		double BestDistance = TNumericLimits<double>::Max();
		for (const FTheatreDressingEntry& Entry : Entries)
		{
			if (!Entry.IsProposed())
			{
				continue;
			}
			for (const FTheatreDressingPart& Part : Entry.Parts)
			{
				double Distance = 0.0;
				if (RayHitsPart(Origin, Direction, Part, Distance) && Distance < BestDistance)
				{
					BestDistance = Distance;
					Best = Entry.EntryId;
				}
			}
		}
		return Best;
	}

	FString TrimReason(const FString& Reason, int32 MaxChars)
	{
		FString One = Reason.Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" ")).TrimStartAndEnd();
		if (One.Len() > MaxChars && MaxChars > 3)
		{
			One = One.Left(MaxChars - 3).TrimEnd() + TEXT("...");
		}
		return One;
	}

	FString LastErrorLine(const FString& PythonError)
	{
		TArray<FString> Lines;
		PythonError.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
		for (int32 I = Lines.Num() - 1; I >= 0; --I)
		{
			const FString Line = Lines[I].TrimStartAndEnd();
			if (!Line.IsEmpty())
			{
				return Line;
			}
		}
		return PythonError.TrimStartAndEnd();
	}

	const TCHAR* const PartialRegistrationHint = TEXT("propose again to register refused items");

	FString FormatRegistrationText(const FTheatreDressingRegistration& Registration, const TArray<FTheatreDressingEntry>& Entries)
	{
		FString Line = Registration.Message.IsEmpty()
			? FString::Printf(TEXT("Catalog: %s"), *Registration.State)
			: FString::Printf(TEXT("Catalog: %s - %s"), *Registration.State, *Registration.Message);
		if (!Registration.HasItemRefusals())
		{
			return Line; // incl. a partial whose items all registered but whose catalog rows are pending: nothing to re-propose
		}
		for (const FTheatreDressingRegistrationItem& Item : Registration.Items)
		{
			if (!Item.Status.Equals(TEXT("refused"), ESearchCase::IgnoreCase))
			{
				continue;
			}
			FString Name = Item.DressingId;
			for (const FTheatreDressingEntry& Entry : Entries)
			{
				if (Entry.DressingId == Item.DressingId && !Entry.Name.IsEmpty())
				{
					Name = Entry.Name;
					break;
				}
			}
			const FString Why = !Item.Message.IsEmpty() ? Item.Message : (!Item.ErrorCode.IsEmpty() ? Item.ErrorCode : FString(TEXT("refused")));
			Line += FString::Printf(TEXT("\n  refused: %s - %s"), *Name, *Why);
		}
		Line += FString::Printf(TEXT("\n%s"), PartialRegistrationHint);
		return Line;
	}

	FString ChatSurfaceFor(bool bSetDesignMode, bool bProposalOpenForStage)
	{
		return (bSetDesignMode && bProposalOpenForStage) ? FString(TEXT("dressing")) : FString();
	}
}

// ---------------------------------------------------------------------------------------------------------- hover

void FTheatreDressingHover::SetConsole(const FString& EntryIdOrNone)
{
	if (EntryIdOrNone.IsEmpty() || EntryIdOrNone.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		Console.Reset();
	}
	else
	{
		Console = EntryIdOrNone;
	}
}

void FTheatreDressingHover::Prune(const TSet<FString>& LiveEntryIds)
{
	for (FString* Slot : {&Console, &Row, &Viewport})
	{
		if (!Slot->IsEmpty() && !LiveEntryIds.Contains(*Slot))
		{
			Slot->Reset();
		}
	}
}

FString FTheatreDressingHover::Effective() const
{
	if (!Console.IsEmpty())
	{
		return Console;
	}
	if (!Row.IsEmpty())
	{
		return Row;
	}
	return Viewport;
}
