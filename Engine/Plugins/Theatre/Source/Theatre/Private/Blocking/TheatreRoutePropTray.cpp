// Copyright Mihira Visual Labs Pvt Ltd.

#include "Blocking/TheatreRoutePropTray.h"

#include "Math/RotationMatrix.h"

namespace TheatreRoutePropTray
{
	namespace
	{
		const TCHAR* GGround = TEXT("ground");

		/** One decimal, no "-0.0". */
		FString PropTrayNum(double V)
		{
			const double R = FMath::RoundToDouble(V * 10.0) / 10.0;
			return FString::Printf(TEXT("%.1f"), R == 0.0 ? 0.0 : R);
		}

		/** Whole degrees, no "-0". */
		FString PropTrayDeg(double V)
		{
			const double R = FMath::RoundToDouble(V);
			return FString::Printf(TEXT("%.0f"), R == 0.0 ? 0.0 : R);
		}
	}

	EFollowGround FollowGroundState(const TArray<FString>& HeightModes)
	{
		int32 NumGround = 0;
		for (const FString& Mode : HeightModes)
		{
			NumGround += Mode == GGround ? 1 : 0;
		}
		if (NumGround == 0)
		{
			return EFollowGround::Off;
		}
		return NumGround == HeightModes.Num() ? EFollowGround::On : EFollowGround::Mixed;
	}

	TArray<FHeightWrite> FollowGroundWrites(const TArray<TPair<FString, FString>>& Marks, bool bOn)
	{
		TArray<FHeightWrite> Out;
		for (const TPair<FString, FString>& Mark : Marks)
		{
			const bool bGround = Mark.Value == GGround;
			if (bOn != bGround)
			{
				FHeightWrite W;
				W.MarkName = Mark.Key;
				W.bGround = bOn;
				Out.Add(MoveTemp(W));
			}
		}
		return Out;
	}

	bool NewMarkFollowsGround(const FString& Body, const TArray<FString>& HeightModes)
	{
		return Body == TEXT("prop") && HeightModes.Num() > 0 && FollowGroundState(HeightModes) == EFollowGround::On;
	}

	FString FollowGroundLabel(EFollowGround State)
	{
		switch (State)
		{
		case EFollowGround::On: return TEXT("Follow ground: on");
		case EFollowGround::Mixed: return TEXT("Follow ground: mixed");
		default: return TEXT("Follow ground: off");
		}
	}

	FString JointWords(const FString& Joint)
	{
		if (Joint == TEXT("hand_r"))
		{
			return TEXT("right hand");
		}
		if (Joint == TEXT("hand_l"))
		{
			return TEXT("left hand");
		}
		if (Joint == TEXT("spine_05"))
		{
			return TEXT("back");
		}
		return Joint;
	}

	FString HeldByLabel(const FString& HolderName, const FString& Joint)
	{
		if (HolderName.IsEmpty())
		{
			return TEXT("Not held");
		}
		const FString Words = JointWords(Joint.IsEmpty() ? FString(TEXT("hand_r")) : Joint);
		return FString::Printf(TEXT("Held by %s - %s"), *HolderName, *Words);
	}

	FString WeaponPillLabel(const FString& HoldWeapon, const FString& FromProp)
	{
		if (HoldWeapon.IsEmpty())
		{
			return FromProp.IsEmpty() ? FString(TEXT("as: not a weapon")) : FString::Printf(TEXT("as: %s (the prop's)"), *FromProp);
		}
		return HoldWeapon == TEXT("none") ? FString(TEXT("as: not a weapon")) : FString::Printf(TEXT("as: %s"), *HoldWeapon);
	}

	FString HoldsLine(const TArray<TPair<FString, FString>>& PropsAndJoints)
	{
		if (PropsAndJoints.Num() == 0)
		{
			return FString();
		}
		TArray<FString> Parts;
		for (const TPair<FString, FString>& P : PropsAndJoints)
		{
			Parts.Add(FString::Printf(TEXT("%s (%s)"), *P.Key, *JointWords(P.Value.IsEmpty() ? FString(TEXT("hand_r")) : P.Value)));
		}
		return TEXT("Holds: ") + FString::Join(Parts, TEXT(", "));
	}

	FString GripLine(const TOptional<FVector>& Location, const FVector& Forward, const FVector& Up, bool bIdentity)
	{
		if (bIdentity)
		{
			return TEXT("grip: on the joint (none set)");
		}
		if (!Location.IsSet())
		{
			return TEXT("grip: unknown until the holder is found");
		}
		const FRotator R = FRotationMatrix::MakeFromXZ(Forward, Up).Rotator();
		const FVector& L = Location.GetValue();
		return FString::Printf(TEXT("grip %s, %s, %s cm, turned yaw %s, pitch %s, roll %s"),
			*PropTrayNum(L.X), *PropTrayNum(L.Y), *PropTrayNum(L.Z), *PropTrayDeg(R.Yaw), *PropTrayDeg(R.Pitch), *PropTrayDeg(R.Roll));
	}

	FString CopySourceLabel(const FCopySource& Source)
	{
		if (Source.HolderName.IsEmpty())
		{
			return Source.PropName;
		}
		return FString::Printf(TEXT("%s (%s - %s)"), *Source.PropName, *Source.HolderName,
			*JointWords(Source.Joint.IsEmpty() ? FString(TEXT("hand_r")) : Source.Joint));
	}

	TArray<FCopySource> CopySources(const TArray<FCopySource>& Candidates, const FString& OwnTakePath)
	{
		TArray<FCopySource> Out;
		TSet<FString> Seen;
		for (const FCopySource& C : Candidates)
		{
			if (C.TakePath.IsEmpty() || C.TakePath == OwnTakePath || Seen.Contains(C.TakePath))
			{
				continue;
			}
			Seen.Add(C.TakePath);
			Out.Add(C);
		}
		return Out;
	}

	FString CompactNum(double V)
	{
		const double R = FMath::RoundToDouble(V * 10.0) / 10.0;
		FString S = FString::Printf(TEXT("%.1f"), R == 0.0 ? 0.0 : R);
		if (S.EndsWith(TEXT(".0")))
		{
			S.LeftChopInline(2);
		}
		return S;
	}

	FString PropFollowLabel(const FString& LeaderName, const FString& Mode, TOptional<double> SpacingCm, TOptional<double> DelaySeconds,
		double LateralCm)
	{
		if (LeaderName.IsEmpty())
		{
			return TEXT("Not following");
		}
		TArray<FString> Parts;
		if (Mode == TEXT("delay"))
		{
			if (DelaySeconds.IsSet())
			{
				Parts.Add(FString::Printf(TEXT("%s s behind"), *CompactNum(DelaySeconds.GetValue())));
			}
		}
		else if (SpacingCm.IsSet())
		{
			Parts.Add(FString::Printf(TEXT("%s cm behind"), *CompactNum(SpacingCm.GetValue())));
		}
		if (FMath::Abs(LateralCm) >= 0.05)
		{
			Parts.Add(FString::Printf(TEXT("%s cm %s"), *CompactNum(FMath::Abs(LateralCm)), LateralCm > 0.0 ? TEXT("right") : TEXT("left")));
		}
		return Parts.Num() == 0
			? FString::Printf(TEXT("Follows %s"), *LeaderName)
			: FString::Printf(TEXT("Follows %s - %s"), *LeaderName, *FString::Join(Parts, TEXT(", ")));
	}

	FString CameraFollowLabel(const FString& VehicleName, const FVector& Offset)
	{
		if (VehicleName.IsEmpty())
		{
			return TEXT("Not following");
		}
		TArray<FString> Parts;
		const auto Say = [&Parts](double V, const TCHAR* Plus, const TCHAR* Minus)
		{
			if (FMath::Abs(V) >= 0.05)
			{
				Parts.Add(FString::Printf(TEXT("%s cm %s"), *CompactNum(FMath::Abs(V)), V > 0.0 ? Plus : Minus));
			}
		};
		Say(Offset.X, TEXT("ahead"), TEXT("behind"));
		Say(Offset.Y, TEXT("right"), TEXT("left"));
		Say(Offset.Z, TEXT("up"), TEXT("down"));
		return FString::Printf(TEXT("Follows %s - %s"), *VehicleName, Parts.Num() == 0 ? TEXT("on the vehicle") : *FString::Join(Parts, TEXT(", ")));
	}

	FString FollowBlocksMarksReason(const FString& Body, const FString& FollowedName)
	{
		if (FollowedName.IsEmpty())
		{
			return FString();
		}
		if (Body == TEXT("camera"))
		{
			return FString::Printf(TEXT("This camera follows %s for the whole shot, so its take has only the START mark. Clear the follow to give it marks of its own."),
				*FollowedName);
		}
		return FString::Printf(TEXT("This prop follows %s for the whole shot: its path is its leader's, so its take has only the START mark. Set Follows to none to give it marks of its own."),
			*FollowedName);
	}

	FString HeldCannotFollowReason(const FString& HolderName)
	{
		return FString::Printf(TEXT("%s holds this prop, so it cannot also follow a leader (a prop has one driver). Set Held by to Not held first."), *HolderName);
	}

	FString FollowerCannotBeHeldReason(const FString& LeaderName)
	{
		return FString::Printf(TEXT("This prop follows %s, so a character cannot also hold it (a prop has one driver). Set Follows to none first."), *LeaderName);
	}
}
