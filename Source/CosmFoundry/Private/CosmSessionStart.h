#pragma once

#include "Misc/Parse.h"

namespace CosmSessionStart
{
	// A menu-initiated game and a real handoff both take priority over the
	// standalone surface smoke-test flag inherited from process startup.
	inline bool ShouldOpenTestSurface(bool bNewSession, bool bHasLandingSite, const TCHAR* Args)
	{
		return !bNewSession && !bHasLandingSite && FParse::Param(Args, TEXT("CosmSurface"));
	}

	enum class EMode { Surface, Resume, Career, Base, FreeFlight };

	// An explicit menu choice supersedes inherited process flags on the next map.
	inline EMode Resolve(bool bSurface, bool bLoading, bool bNewSession, bool bCareer, const TCHAR* Args)
	{
		if (bSurface) { return EMode::Surface; }
		if (bLoading) { return EMode::Resume; }
		if (bNewSession) { return bCareer ? EMode::Career : EMode::Base; }
		if (FParse::Param(Args, TEXT("CosmCareer"))) { return EMode::Career; }
		return FParse::Param(Args, TEXT("CosmDemoBase")) ? EMode::Base : EMode::FreeFlight;
	}
}
