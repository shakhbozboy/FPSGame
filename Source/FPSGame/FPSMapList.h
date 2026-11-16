#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "FPSMapList.generated.h"

// One playable map in the host's map choice.
USTRUCT()
struct FFPSMapEntry
{
	GENERATED_BODY()

	// Package path, e.g. /Game/Maps/TestMap.
	UPROPERTY(Config)
	FString Path;

	// Name shown in the menu.
	UPROPERTY(Config)
	FString Name;
};

// Maps the host can choose in the start menu, in order (the first is selected by default).
// Config/DefaultGame.ini, [/Script/FPSGame.FPSMapList]:  +Maps=(Path="/Game/Maps/TestMap",Name="Arena")
// A new map also needs +MapsToCook in [/Script/UnrealEd.ProjectPackagingSettings] to be in packaged builds.
UCLASS(Config = Game)
class FPSGAME_API UFPSMapList : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Config)
	TArray<FFPSMapEntry> Maps;
};
