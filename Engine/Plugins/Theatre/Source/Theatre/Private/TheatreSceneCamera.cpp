// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSceneCamera.h"

#include "Widgets/STheatreToast.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSceneCamera, Log, All);

namespace TheatreSceneCamera
{
	bool RefuseProtectedPrimPath(FStringView PrimPath, const TCHAR* Action)
	{
		if (!IsProtectedPrimPath(PrimPath))
		{
			return false;
		}
		UE_LOG(LogTheatreSceneCamera, Warning,
			TEXT("Refused '%s' on %.*s: it is the scene camera (cam_<scope>) or its scope, which Theatre bakes itself and nothing else may open, pilot or edit."),
			Action, PrimPath.Len(), PrimPath.GetData());
		STheatreToast::Show(FText::Format(
			NSLOCTEXT("TheatreSceneCamera", "Refused", "Scene camera is managed by Theatre - cannot {0}."),
			FText::FromString(Action)));
		return true;
	}

	bool IsProtectedPrimPath(FStringView PrimPath)
	{
		// scene_camera_guard.py strips the candidate before matching.
		FStringView Rest = PrimPath.TrimStartAndEnd();

		// ^/world/(?P<scope>[^/.]+)/cameras ...
		const FStringView WorldPrefix = TEXTVIEW("/world/");
		if (!Rest.StartsWith(WorldPrefix, ESearchCase::CaseSensitive))
		{
			return false;
		}
		Rest.RightChopInline(WorldPrefix.Len());

		int32 SlashIdx = INDEX_NONE;
		if (!Rest.FindChar(TEXT('/'), SlashIdx))
		{
			return false;
		}
		const FStringView Scope = Rest.Left(SlashIdx);
		int32 DotIdx = INDEX_NONE;
		if (Scope.IsEmpty() || Scope.FindChar(TEXT('.'), DotIdx))
		{
			return false;
		}
		Rest.RightChopInline(SlashIdx + 1);

		const FStringView Cameras = TEXTVIEW("cameras");
		if (!Rest.StartsWith(Cameras, ESearchCase::CaseSensitive))
		{
			return false;
		}
		Rest.RightChopInline(Cameras.Len());

		// CAMERAS_SCOPE: ^/world/[^/.]+/cameras/?$
		if (Rest.IsEmpty() || Rest.Equals(TEXTVIEW("/"), ESearchCase::CaseSensitive))
		{
			return true;
		}

		// SCENE_CAMERA: .../cameras/cam_(?P=scope)(?:[/.].*)?$
		const FStringView CamPrefix = TEXTVIEW("/cam_");
		if (!Rest.StartsWith(CamPrefix, ESearchCase::CaseSensitive))
		{
			return false;
		}
		Rest.RightChopInline(CamPrefix.Len());
		if (!Rest.StartsWith(Scope, ESearchCase::CaseSensitive))
		{
			return false;
		}
		Rest.RightChopInline(Scope.Len());

		// Exact end, a child prim, or a property. "cam_sc_01x" is a different camera.
		return Rest.IsEmpty() || Rest[0] == TEXT('/') || Rest[0] == TEXT('.');
	}
}
