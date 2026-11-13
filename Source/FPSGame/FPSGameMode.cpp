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
#include "FPSMainMenu.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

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

bool AFPSGameMode::IsHeadlessHost(const UWorld* World)
{
	return World && World->GetNetMode() == NM_ListenServer
		&& (FParse::Param(FCommandLine::Get(), TEXT("HeadlessHost")) || !FApp::CanEverRender());
}

bool AFPSGameMode::IsHeadlessHostPlayer(const AController* Controller) const
{
	return Controller && Controller->IsLocalController() && IsHeadlessHost(GetWorld());
}

void AFPSGameMode::PostLogin(APlayerController* NewPlayer)
{
	if (IsHeadlessHostPlayer(NewPlayer))
	{
		if (AFPSPlayerState* PS = NewPlayer->GetPlayerState<AFPSPlayerState>())
		{
			PS->Team = -1;
			PS->SetIsSpectator(true);
			PS->SetIsOnlyASpectator(true);
		}
		UE_LOG(LogTemp, Warning, TEXT("[NET] headless host: server's own player is a hidden spectator"));
		Super::PostLogin(NewPlayer);
		return;
	}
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
		// Team picked in the menu (?Team=0|1) wins; otherwise go to the smaller team.
		const bool bChosen = PS->Team == 0 || PS->Team == 1;
		if (!bChosen)
		{
			PS->Team = Counts[1] < Counts[0] ? 1 : 0;
		}
		UE_LOG(LogTemp, Warning, TEXT("[NET] %s joined team %s%s (A=%d B=%d before)"), *PS->GetPlayerName(), PS->Team == 0 ? TEXT("A") : TEXT("B"), bChosen ? TEXT(" (chosen)") : TEXT(""), Counts[0], Counts[1]);
	}
	Super::PostLogin(NewPlayer);
}

FString AFPSGameMode::InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
	const FString Result = Super::InitNewPlayer(NewPlayerController, UniqueId, Options, Portal);
	if (AFPSPlayerState* PS = NewPlayerController ? NewPlayerController->GetPlayerState<AFPSPlayerState>() : nullptr)
	{
		const int32 Wanted = UGameplayStatics::GetIntOption(Options, TEXT("Team"), -1);
		if (Wanted == 0 || Wanted == 1)
		{
			PS->Team = Wanted;
		}
	}
	return Result;
}

bool AFPSGameMode::IsMenuMode() const
{
	if (GetNetMode() != NM_Standalone)
	{
		return false;
	}
	for (const TCHAR* Flag : { TEXT("NoMenu"), TEXT("GrenadeTest"), TEXT("DeathTest"), TEXT("SniperTest"), TEXT("GunAngleLog"), TEXT("NetTest") })
	{
		if (FParse::Param(FCommandLine::Get(), Flag))
		{
			return false;
		}
	}
	return true;
}

void AFPSGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	if (IsHeadlessHostPlayer(NewPlayer))
	{
		return; // no pawn for the headless server's own player
	}
	if (!IsMenuMode() || !NewPlayer || !NewPlayer->IsLocalController())
	{
		Super::HandleStartingNewPlayer_Implementation(NewPlayer);
		return;
	}
	// Menu: no pawn; the camera looks over the map from above the player start.
	if (AActor* Start = FindPlayerStart(NewPlayer))
	{
		NewPlayer->SetInitialLocationAndRotation(Start->GetActorLocation() + FVector(-900.f, 0.f, 450.f), FRotator(-18.f, 0.f, 0.f));
	}
	SFPSMainMenu::Show(NewPlayer);
}

void AFPSGameMode::RestartPlayer(AController* NewPlayer)
{
	if (IsHeadlessHostPlayer(NewPlayer))
	{
		return; // also skipped when a new round respawns everyone
	}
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

	// No individual respawn: dead players wait until one team is wiped out, then everyone respawns.
	const int32 Wiped = FindWipedTeam();
	if (Wiped >= 0 && !bRoundEnding)
	{
		bRoundEnding = true;
		UE_LOG(LogTemp, Warning, TEXT("[ROUND] round %d over: team %s eliminated, next round in %.0fs"), RoundNumber, Wiped == 0 ? TEXT("A") : TEXT("B"), RoundRestartDelay);
		FTimerHandle Handle;
		GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &AFPSGameMode::StartNextRound), RoundRestartDelay, false);
	}
}

int32 AFPSGameMode::FindWipedTeam() const
{
	int32 Members[2] = { 0, 0 };
	int32 Alive[2] = { 0, 0 };
	for (APlayerState* PSBase : GameState->PlayerArray)
	{
		const AFPSPlayerState* PS = Cast<AFPSPlayerState>(PSBase);
		if (!PS || PS->Team < 0 || PS->Team > 1)
		{
			continue;
		}
		Members[PS->Team]++;
		const AFPSCharacter* Char = Cast<AFPSCharacter>(PS->GetPawn());
		if (Char && !Char->IsDead())
		{
			Alive[PS->Team]++;
		}
	}
	for (int32 Team = 0; Team < 2; ++Team)
	{
		if (Members[Team] > 0 && Alive[Team] == 0)
		{
			return Team;
		}
	}
	return -1;
}

void AFPSGameMode::StartNextRound()
{
	bRoundEnding = false;
	RoundNumber++;
	UE_LOG(LogTemp, Warning, TEXT("[ROUND] round %d start"), RoundNumber);
	// Everyone, alive or dead, goes back to their team's spawn with a fresh pawn.
	for (FConstControllerIterator It = GetWorld()->GetControllerIterator(); It; ++It)
	{
		AController* C = It->Get();
		if (!C || !C->GetPlayerState<AFPSPlayerState>())
		{
			continue;
		}
		if (APawn* Old = C->GetPawn())
		{
			C->UnPossess();
			Old->Destroy();
		}
		RestartPlayer(C);
	}
}
