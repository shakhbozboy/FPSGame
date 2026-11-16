#include "FPSGameMode.h"
#include "FPSCharacter.h"
#include "FPSHUD.h"
#include "FPSPlayerState.h"
#include "FPSGameState.h"
#include "FPSBackendSubsystem.h"
#include "FPSBotController.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "EngineUtils.h"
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
	BotControllerClass = AFPSBotController::StaticClass();
}

void AFPSGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	const UFPSBotSettings* Settings = BotSettings ? BotSettings.Get() : GetDefault<UFPSBotSettings>();
	BotsWanted[0] = FMath::Clamp(UGameplayStatics::GetIntOption(Options, TEXT("BotsA"), 0), 0, Settings->MaxPerTeam);
	BotsWanted[1] = FMath::Clamp(UGameplayStatics::GetIntOption(Options, TEXT("BotsB"), 0), 0, Settings->MaxPerTeam);
	BotSkill = (EBotSkill)FMath::Clamp(UGameplayStatics::GetIntOption(Options, TEXT("BotSkill"), (int32)EBotSkill::Medium), 0, (int32)EBotSkill::Expert);
}

void AFPSGameMode::SpawnBots()
{
	if (IsMenuMode() || !BotControllerClass)
	{
		return;
	}
	const UFPSBotSettings* Settings = BotSettings ? BotSettings.Get() : GetDefault<UFPSBotSettings>();
	const UEnum* SkillEnum = StaticEnum<EBotSkill>();
	int32 NameIndex = 0;
	for (int32 Team = 0; Team < 2; ++Team)
	{
		for (int32 i = 0; i < BotsWanted[Team]; ++i)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AFPSBotController* Bot = GetWorld()->SpawnActor<AFPSBotController>(BotControllerClass, Params);
			if (!Bot)
			{
				continue;
			}
			Bot->InitBot(BotSkill, Settings);
			if (AFPSPlayerState* PS = Bot->GetPlayerState<AFPSPlayerState>())
			{
				const FString Name = Settings->Names.IsValidIndex(NameIndex) ? Settings->Names[NameIndex] : FString::FromInt(NameIndex + 1);
				PS->Team = Team;
				PS->SetPlayerName(FString::Printf(TEXT("Bot %s"), *Name));
				PS->SetIsABot(true);
			}
			++NameIndex;
			RestartPlayer(Bot);
		}
	}
	if (NameIndex > 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[BOT] spawned %d bot(s): team A %d, team B %d, skill %s"), NameIndex, BotsWanted[0], BotsWanted[1],
			*SkillEnum->GetDisplayNameTextByValue((int64)BotSkill).ToString());
	}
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
	SpawnBots();
	BeginRoundClock();
}

bool AFPSGameMode::IsHeadlessHost(const UWorld* World)
{
	return World && World->GetNetMode() == NM_ListenServer
		&& (FParse::Param(FCommandLine::Get(), TEXT("HeadlessHost")) || !FApp::CanEverRender());
}

bool AFPSGameMode::IsHeadlessHostPlayer(const AController* Controller) const
{
	// Only the server's own human slot; bots are local controllers too but must still play.
	return Controller && Controller->IsPlayerController() && Controller->IsLocalController() && IsHeadlessHost(GetWorld());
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
	// Place within the team (not among all players), so bots and players fill rows without overlapping.
	int32 Index = 0;
	for (const APlayerState* Other : GameState->PlayerArray)
	{
		if (Other == PS)
		{
			break;
		}
		const AFPSPlayerState* OtherPS = Cast<AFPSPlayerState>(Other);
		Index += OtherPS && OtherPS->Team == PS->Team ? 1 : 0;
	}
	const int32 RowSize = FMath::Max(SpawnRowSize, 1);
	const float Across = ((Index % RowSize) - (RowSize - 1) * 0.5f) * SpawnSpacing;
	FVector Location;
	FRotator Facing(0.f, PS->Team == 0 ? 0.f : 180.f, 0.f);
	if (const APlayerStart* TeamStart = FindTeamStart(PS->Team))
	{
		// Map with team spawns (PlayerStartTag A / B): rows behind the team's start, facing where it faces.
		const FVector Forward = TeamStart->GetActorForwardVector().GetSafeNormal2D();
		const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
		Location = TeamStart->GetActorLocation() - Forward * ((Index / RowSize) * SpawnRowGap) + Right * Across;
		Facing = FRotator(0.f, TeamStart->GetActorRotation().Yaw, 0.f);
	}
	else
	{
		// Each team spawns in a line on its own side of the map's player start, facing the other team.
		Location = Start->GetActorLocation() + FVector(Side * (TeamSpawnDistance + (Index / RowSize) * SpawnRowGap), Across, 0.f);
	}
	FHitResult Ground;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(TeamSpawn), false);
	if (GetWorld()->LineTraceSingleByChannel(Ground, Location + FVector(0.f, 0.f, 600.f), Location - FVector(0.f, 0.f, 2000.f), ECC_Visibility, Params))
	{
		Location = Ground.ImpactPoint + FVector(0.f, 0.f, 100.f);
	}
	UE_LOG(LogTemp, Warning, TEXT("[NET] spawn %s team %d at %s"), *PS->GetPlayerName(), PS->Team, *Location.ToString());
	RestartPlayerAtTransform(NewPlayer, FTransform(Facing, Location));
	if (!NewPlayer->GetPawn())
	{
		// Spot blocked: fall back to the normal start.
		Super::RestartPlayer(NewPlayer);
	}
}

APlayerStart* AFPSGameMode::FindTeamStart(int32 Team) const
{
	const FName Tag = Team == 0 ? FName(TEXT("A")) : FName(TEXT("B"));
	for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
	{
		if (It->PlayerStartTag == Tag)
		{
			return *It;
		}
	}
	return nullptr;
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
	if (Wiped >= 0)
	{
		EndRound(1 - Wiped);
	}
}

void AFPSGameMode::EndRound(int32 Winner)
{
	if (bRoundEnding)
	{
		return;
	}
	bRoundEnding = true;
	GetWorldTimerManager().ClearTimer(TimerHandle_RoundTime);
	float Delay = RoundRestartDelay;
	if (AFPSGameState* GS = GetGameState<AFPSGameState>())
	{
		GS->RoundWinner = Winner;
		if (Winner == 0 || Winner == 1)
		{
			int32& Rounds = Winner == 0 ? GS->TeamARounds : GS->TeamBRounds;
			Rounds++;
			if (Rounds >= GS->RoundsToWin)
			{
				GS->MatchWinner = Winner;
				Delay = MatchRestartDelay;
			}
		}
		GS->NextRoundAt = GS->GetServerWorldTimeSeconds() + Delay;
		UE_LOG(LogTemp, Warning, TEXT("[ROUND] round %d over: winner %d, rounds A %d - B %d%s, next in %.0fs"), GS->RoundNumber, Winner,
			GS->TeamARounds, GS->TeamBRounds, GS->MatchWinner >= 0 ? TEXT(" (match won)") : TEXT(""), Delay);
	}
	FTimerHandle Handle;
	GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &AFPSGameMode::StartNextRound), Delay, false);
}

void AFPSGameMode::OnRoundTimeUp()
{
	int32 Members[2], Alive[2];
	CountTeams(Members, Alive);
	EndRound(Alive[0] > Alive[1] ? 0 : Alive[1] > Alive[0] ? 1 : 2);
}

void AFPSGameMode::BeginRoundClock()
{
	if (IsMenuMode())
	{
		return;
	}
	if (AFPSGameState* GS = GetGameState<AFPSGameState>())
	{
		GS->RoundsToWin = RoundsToWin;
		GS->RoundWinner = -1;
		GS->NextRoundAt = 0.f;
		GS->RoundEndsAt = GS->GetServerWorldTimeSeconds() + RoundTimeLimit;
	}
	GetWorldTimerManager().SetTimer(TimerHandle_RoundTime, this, &AFPSGameMode::OnRoundTimeUp, RoundTimeLimit, false);
}

void AFPSGameMode::CountTeams(int32 OutMembers[2], int32 OutAlive[2]) const
{
	OutMembers[0] = OutMembers[1] = OutAlive[0] = OutAlive[1] = 0;
	for (APlayerState* PSBase : GameState->PlayerArray)
	{
		const AFPSPlayerState* PS = Cast<AFPSPlayerState>(PSBase);
		if (!PS || PS->Team < 0 || PS->Team > 1)
		{
			continue;
		}
		OutMembers[PS->Team]++;
		const AFPSCharacter* Char = Cast<AFPSCharacter>(PS->GetPawn());
		if (Char && !Char->IsDead())
		{
			OutAlive[PS->Team]++;
		}
	}
}

int32 AFPSGameMode::FindWipedTeam() const
{
	int32 Members[2], Alive[2];
	CountTeams(Members, Alive);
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
	if (AFPSGameState* GS = GetGameState<AFPSGameState>())
	{
		if (GS->MatchWinner >= 0)
		{
			// New match: rounds, team kills and everyone's K/D start over.
			GS->MatchWinner = -1;
			GS->TeamARounds = GS->TeamBRounds = 0;
			GS->TeamAScore = GS->TeamBScore = 0;
			RoundNumber = 1;
			for (APlayerState* PSBase : GS->PlayerArray)
			{
				if (AFPSPlayerState* PS = Cast<AFPSPlayerState>(PSBase))
				{
					PS->Kills = PS->Deaths = 0;
				}
			}
		}
		GS->RoundNumber = RoundNumber;
	}
	BeginRoundClock();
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
