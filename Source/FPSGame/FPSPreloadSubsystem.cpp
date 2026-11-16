#include "FPSPreloadSubsystem.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/App.h"

void UFPSPreloadSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (IsRunningDedicatedServer() || !FApp::CanEverRender())
	{
		return; // headless servers have nothing to show; they load on demand
	}

	TArray<FSoftObjectPath> ToLoad;
	for (const FSoftObjectPath& Path : PreloadAssets)
	{
		if (Path.IsValid())
		{
			ToLoad.AddUnique(Path);
		}
	}
	if (PreloadFolders.Num() > 0)
	{
		// At startup (uncooked) the registry is often still scanning: wait for it, or the folders look empty.
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
		if (Registry.IsLoadingAssets())
		{
			Registry.OnFilesLoaded().AddUObject(this, &UFPSPreloadSubsystem::LoadFolders);
		}
		else
		{
			LoadFolders();
		}
	}
	if (ToLoad.Num() == 0)
	{
		bDone = true;
		return;
	}
	StartTime = FPlatformTime::Seconds();
	UE_LOG(LogTemp, Warning, TEXT("[PRELOAD] loading %d assets in the background"), ToLoad.Num());
	Handle = Streamable.RequestAsyncLoad(ToLoad, FStreamableDelegate::CreateUObject(this, &UFPSPreloadSubsystem::OnLoaded),
		FStreamableManager::AsyncLoadHighPriority, true);
}

void UFPSPreloadSubsystem::LoadFolders()
{
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	TArray<FSoftObjectPath> ToLoad;
	for (const FString& Folder : PreloadFolders)
	{
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPath(FName(*Folder), Assets, true);
		for (const FAssetData& Asset : Assets)
		{
			ToLoad.AddUnique(Asset.GetSoftObjectPath());
		}
	}
	UE_LOG(LogTemp, Warning, TEXT("[PRELOAD] loading %d assets from %d folder(s)"), ToLoad.Num(), PreloadFolders.Num());
	if (ToLoad.Num() > 0)
	{
		const double FolderStart = FPlatformTime::Seconds();
		FolderHandle = Streamable.RequestAsyncLoad(ToLoad, FStreamableDelegate::CreateWeakLambda(this, [FolderStart]()
		{
			UE_LOG(LogTemp, Warning, TEXT("[PRELOAD] folders done in %.1f s"), FPlatformTime::Seconds() - FolderStart);
		}), FStreamableManager::AsyncLoadHighPriority, true);
	}
}

void UFPSPreloadSubsystem::OnLoaded()
{
	bDone = true;
	UE_LOG(LogTemp, Warning, TEXT("[PRELOAD] done in %.1f s"), FPlatformTime::Seconds() - StartTime);
}

void UFPSPreloadSubsystem::Deinitialize()
{
	if (Handle.IsValid())
	{
		Handle->ReleaseHandle();
		Handle.Reset();
	}
	if (FolderHandle.IsValid())
	{
		FolderHandle->ReleaseHandle();
		FolderHandle.Reset();
	}
	FAssetRegistryModule::GetRegistry().OnFilesLoaded().RemoveAll(this);
	Super::Deinitialize();
}
