// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSiteRoot.h"

#include "HAL/PlatformMisc.h"
#include "Internationalization/Text.h"

#define LOCTEXT_NAMESPACE "TheatreSiteRoot"

namespace TheatreSiteRootImpl
{
	bool IsAsciiLetter(TCHAR C)
	{
		return (C >= TEXT('A') && C <= TEXT('Z')) || (C >= TEXT('a') && C <= TEXT('z'));
	}

	bool IsSlash(TCHAR C)
	{
		return C == TEXT('/') || C == TEXT('\\');
	}

	FText ErrorForKind(const FString& Kind)
	{
		if (Kind == TEXT("unset"))
		{
			return LOCTEXT("SiteRootUnset", "PROJECTS_ROOT_DIR is not set (the launcher injects it).");
		}
		if (Kind == TEXT("unc"))
		{
			return LOCTEXT("SiteRootUnc", "PROJECTS_ROOT_DIR is a UNC path; v1 needs a drive root such as T:.");
		}
		if (Kind == TEXT("subfolder"))
		{
			return LOCTEXT("SiteRootSubfolder", "PROJECTS_ROOT_DIR points at a folder below a drive; v1 needs the drive root itself, such as T:.");
		}
		return LOCTEXT("SiteRootNotDriveRoot", "PROJECTS_ROOT_DIR is not a drive root; v1 needs a drive letter and colon such as T:.");
	}
}

bool TheatreSiteRoot::Normalize(const FString& In, FString& OutRoot, FString& OutErrorKind)
{
	OutRoot.Reset();
	OutErrorKind.Reset();

	if (In.IsEmpty())
	{
		OutErrorKind = TEXT("unset");
		return false;
	}
	if (In.Len() >= 2 && TheatreSiteRootImpl::IsSlash(In[0]) && In[0] == In[1])
	{
		// \\ or // only; a mixed "\/" is not a UNC prefix and falls through to not_drive_root.
		OutErrorKind = TEXT("unc");
		return false;
	}
	if (In.Len() < 2 || !TheatreSiteRootImpl::IsAsciiLetter(In[0]) || In[1] != TEXT(':'))
	{
		OutErrorKind = TEXT("not_drive_root");
		return false;
	}
	for (int32 Index = 2; Index < In.Len(); ++Index)
	{
		if (!TheatreSiteRootImpl::IsSlash(In[Index]))
		{
			OutErrorKind = TEXT("subfolder");
			return false;
		}
	}

	OutRoot = FString::Chr(FChar::ToUpper(In[0])) + TEXT(":");
	return true;
}

bool TheatreSiteRoot::Get(FString& OutRoot, FText& OutError)
{
	OutRoot.Reset();
	OutError = FText::GetEmpty();

	const FString Raw = FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECTS_ROOT_DIR"));
	FString Kind;
	if (Normalize(Raw, OutRoot, Kind))
	{
		return true;
	}
	OutError = TheatreSiteRootImpl::ErrorForKind(Kind);
	return false;
}

#undef LOCTEXT_NAMESPACE
