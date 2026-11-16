#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Engine/StreamableManager.h"
#include "FPSPreloadSubsystem.generated.h"

// Loads what a match needs (character, every weapon with its meshes and textures, body animations, sounds)
// in the background as soon as the game starts, while the player is still in the menu, and keeps it loaded
// across map changes. Without it all of that loads, and (uncooked) compiles, on the game thread in the
// first seconds of a match and freezes the game.
UCLASS(Config = Game)
class FPSGAME_API UFPSPreloadSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	bool IsDone() const { return bDone; }

protected:
	// Single assets or classes (e.g. the character Blueprint, which brings its whole weapon loadout along).
	UPROPERTY(Config)
	TArray<FSoftObjectPath> PreloadAssets;

	// Folders whose assets are all loaded (searched recursively), e.g. the body animation sets.
	UPROPERTY(Config)
	TArray<FString> PreloadFolders;

private:
	void OnLoaded();
	// Folder contents are only known once the asset registry has finished scanning the project.
	void LoadFolders();

	FStreamableManager Streamable;
	TSharedPtr<FStreamableHandle> Handle; // kept for the whole session so nothing is unloaded between matches
	TSharedPtr<FStreamableHandle> FolderHandle;
	double StartTime = 0.0;
	bool bDone = false;
};
