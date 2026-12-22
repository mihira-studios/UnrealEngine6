// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * The studio's site root (the drive that holds every project's `publish/` tree, `T:` today): ONE variable,
 * the environment variable PROJECTS_ROOT_DIR, injected by the launcher. There is no default and no fallback
 * (lead ruling 2026-11-28): unset or malformed is an error that names PROJECTS_ROOT_DIR.
 *
 * v1 accepts a drive root only: a letter, a colon, then nothing or slashes ("T:", "t:\", "T:/"). UNC roots and
 * subfolders are refused. The accepted form and the error kinds are the C++ twin of theatre_py's site-root rule and
 * share its golden file (`theatre_py/tests/data/site_root_vectors.json`, automation test `Theatre.SiteRoot.Vectors`).
 */
namespace TheatreSiteRoot
{
	/**
	 * Pure check, no environment access. Accepts exactly `^[A-Za-z]:[\\/]*$` and writes the canonical root
	 * (upper-case letter + ":", e.g. "t:\" -> "T:") to OutRoot.
	 * On refusal OutRoot is emptied and OutErrorKind is one of:
	 *   "unset"          empty input
	 *   "unc"            starts with \\ or //
	 *   "subfolder"      a drive root followed by any other path characters ("T:/x")
	 *   "not_drive_root" anything else ("C", "TT:", "1:")
	 * On success OutErrorKind is emptied.
	 */
	THEATRE_API bool Normalize(const FString& In, FString& OutRoot, FString& OutErrorKind);

	/**
	 * Reads PROJECTS_ROOT_DIR and normalizes it. On failure OutRoot is empty and OutError is a plain-words sentence
	 * naming PROJECTS_ROOT_DIR and the problem.
	 */
	THEATRE_API bool Get(FString& OutRoot, FText& OutError);
}
