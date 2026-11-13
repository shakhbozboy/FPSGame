#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FPSGameMode.generated.h"


UCLASS()
class FPSGAME_API AFPSGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AFPSGameMode();

	virtual void StartPlay() override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void RestartPlayer(AController* NewPlayer) override;
	virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal = TEXT("")) override;
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;

	// Started on its own (not hosting or joined, no test flags): show the start menu instead of playing.
	bool IsMenuMode() const;

	// A listen server with nobody sitting at it (-HeadlessHost, or no renderer such as -nullrhi),
	// used to run an always-on server from a normal game build. Its own player is a hidden
	// spectator: no team, no pawn, not counted as a player.
	static bool IsHeadlessHost(const UWorld* World);
	bool IsHeadlessHostPlayer(const AController* Controller) const;

	void OnPlayerDied(AController* PlayerController, AController* Killer = nullptr);

	// True when both controllers are on the same team (and are different players).
	static bool AreTeammates(const AController* A, const AController* B);

	// Distance from the map's player start to each team's spawn line (cm).
	UPROPERTY(EditDefaultsOnly, Category = "Team")
	float TeamSpawnDistance = 1200.f;

	// Seconds between a team being wiped out and the next round starting.
	UPROPERTY(EditDefaultsOnly, Category = "Team")
	float RoundRestartDelay = 3.f;

private:
	// True while waiting for the next round, so a second death doesn't schedule it twice.
	bool bRoundEnding = false;
	int32 RoundNumber = 1;

	// A team with players in it that has nobody alive, or -1.
	int32 FindWipedTeam() const;
	void StartNextRound();
};
