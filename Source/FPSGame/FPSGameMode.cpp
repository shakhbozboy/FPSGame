#include "FPSGameMode.h"
#include "FPSCharacter.h"
#include "FPSHUD.h"
#include "FPSPlayerState.h"
#include "FPSGameState.h"
#include "FPSBackendSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

AFPSGameMode::AFPSGameMode()
{
	DefaultPawnClass = AFPSCharacter::StaticClass();
	HUDClass = AFPSHUD::StaticClass();
	PlayerStateClass = AFPSPlayerState::StaticClass();
	GameStateClass = AFPSGameState::StaticClass();
}

void AFPSGameMode::StartPlay()
{
	Super::StartPlay();
	// Hosted games (listen or dedicated) show up in the backend's server browser.
	const ENetMode Mode = GetNetMode();
	if (Mode == NM_ListenServer || Mode == NM_DedicatedServer)
	{
		if (UFPSBackendSubsystem* Backend = GetGameInstance()->GetSubsystem<UFPSBackendSubsystem>())
		{
			Backend->StartHosting(GetWorld());
		}
	}
}

void AFPSGameMode::PostLogin(APlayerController* NewPlayer)
{
	// Put the new player on the smaller team before they spawn.
	if (AFPSPlayerState* PS = NewPlayer ? NewPlayer->GetPlayerState<AFPSPlayerState>() : nullptr)
	{
		int32 Counts[2] = { 0, 0 };
		for (APlayerState* Other : GameState->PlayerArray)
		{
			const AFPSPlayerState* OtherPS = Cast<AFPSPlayerState>(Other);
			if (OtherPS && OtherPS != PS && OtherPS->Team >= 0)
			{
				Counts[OtherPS->Team]++;
			}
		}
		PS->Team = Counts[1] < Counts[0] ? 1 : 0;
		UE_LOG(LogTemp, Warning, TEXT("[NET] %s joined team %s (A=%d B=%d before)"), *PS->GetPlayerName(), PS->Team == 0 ? TEXT("A") : TEXT("B"), Counts[0], Counts[1]);
	}
	Super::PostLogin(NewPlayer);
}

void AFPSGameMode::RestartPlayer(AController* NewPlayer)
{
	const AFPSPlayerState* PS = NewPlayer ? NewPlayer->GetPlayerState<AFPSPlayerState>() : nullptr;
	AActor* Start = FindPlayerStart(NewPlayer);
	if (!PS || PS->Team < 0 || !Start)
	{
		Super::RestartPlayer(NewPlayer);
		return;
	}

	// Each team spawns in a line on its own side of the map's player start, facing the other team.
	const float Side = PS->Team == 0 ? -1.f : 1.f;
	const int32 Index = GameState->PlayerArray.IndexOfByKey(PS);
	const FVector Base = Start->GetActorLocation();
	FVector Location = Base + FVector(Side * TeamSpawnDistance, ((Index % 4) - 1.5f) * 180.f, 0.f);
	FHitResult Ground;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(TeamSpawn), false);
	if (GetWorld()->LineTraceSingleByChannel(Ground, Location + FVector(0.f, 0.f, 600.f), Location - FVector(0.f, 0.f, 2000.f), ECC_Visibility, Params))
	{
		Location = Ground.ImpactPoint + FVector(0.f, 0.f, 100.f);
	}
	const FRotator Facing(0.f, PS->Team == 0 ? 0.f : 180.f, 0.f);
	UE_LOG(LogTemp, Warning, TEXT("[NET] spawn %s team %d at %s"), *PS->GetPlayerName(), PS->Team, *Location.ToString());
	RestartPlayerAtTransform(NewPlayer, FTransform(Facing, Location));
	if (!NewPlayer->GetPawn())
	{
		// Spot blocked: fall back to the normal start.
		Super::RestartPlayer(NewPlayer);
	}
}

bool AFPSGameMode::AreTeammates(const AController* A, const AController* B)
{
	const AFPSPlayerState* PA = A ? A->GetPlayerState<AFPSPlayerState>() : nullptr;
	const AFPSPlayerState* PB = B ? B->GetPlayerState<AFPSPlayerState>() : nullptr;
	return A != B && PA && PB && PA->Team >= 0 && PA->Team == PB->Team;
}

void AFPSGameMode::OnPlayerDied(AController* PlayerController, AController* Killer)
{
	if (!PlayerController)
	{
		return;
	}

	AFPSPlayerState* VictimPS = PlayerController->GetPlayerState<AFPSPlayerState>();
	AFPSPlayerState* KillerPS = Killer ? Killer->GetPlayerState<AFPSPlayerState>() : nullptr;
	if (VictimPS)
	{
		VictimPS->Deaths++;
	}
	if (KillerPS && Killer != PlayerController && !AreTeammates(Killer, PlayerController))
	{
		KillerPS->Kills++;
		if (AFPSGameState* GS = GetGameState<AFPSGameState>())
		{
			(KillerPS->Team == 0 ? GS->TeamAScore : GS->TeamBScore)++;
		}
	}
	UE_LOG(LogTemp, Warning, TEXT("[NET] %s killed by %s"), VictimPS ? *VictimPS->GetPlayerName() : TEXT("?"), KillerPS ? *KillerPS->GetPlayerName() : TEXT("world"));

	FTimerHandle Handle;
	TWeakObjectPtr<AController> Weak(PlayerController);
	GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, Weak]()
	{
		if (AController* C = Weak.Get())
		{
			if (APawn* Old = C->GetPawn())
			{
				Old->Destroy();
			}
			RestartPlayer(C);
		}
	}), 3.f, false);
}
