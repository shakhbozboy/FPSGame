#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FPSBotSettings.h"
#include "FPSGameMode.generated.h"

class AFPSBotController;


UCLASS()
class FPSGAME_API AFPSGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AFPSGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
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
	float RoundRestartDelay = 4.f;

	// A round ends after this long (seconds); the team with more players alive wins it, equal is a draw.
	UPROPERTY(EditDefaultsOnly, Category = "Match")
	float RoundTimeLimit = 150.f;

	// Round wins needed to take the match; then the scores reset after MatchRestartDelay.
	UPROPERTY(EditDefaultsOnly, Category = "Match")
	int32 RoundsToWin = 8;

	UPROPERTY(EditDefaultsOnly, Category = "Match")
	float MatchRestartDelay = 8.f;

	// Spawn rows: players per row, gap between players in a row and between rows (cm).
	UPROPERTY(EditDefaultsOnly, Category = "Team")
	int32 SpawnRowSize = 4;

	UPROPERTY(EditDefaultsOnly, Category = "Team")
	float SpawnSpacing = 180.f;

	UPROPERTY(EditDefaultsOnly, Category = "Team")
	float SpawnRowGap = 200.f;

	// CPU players. The host picks how many per team and their skill in the menu (travel options
	// ?BotsA=2?BotsB=3?BotSkill=0..3, also usable on a dedicated server's map URL).
	UPROPERTY(EditDefaultsOnly, Category = "Bots")
	TSubclassOf<AFPSBotController> BotControllerClass;

	// Skill profiles and names; empty = UFPSBotSettings defaults.
	UPROPERTY(EditDefaultsOnly, Category = "Bots")
	TObjectPtr<UFPSBotSettings> BotSettings;

private:
	// True while waiting for the next round, so a second death doesn't schedule it twice.
	bool bRoundEnding = false;
	int32 RoundNumber = 1;

	// A team with players in it that has nobody alive, or -1.
	int32 FindWipedTeam() const;
	// Players on each team, and how many of them are alive.
	void CountTeams(int32 OutMembers[2], int32 OutAlive[2]) const;
	// Ends the round: Winner 0 / 1, or 2 for a draw. Starts the break before the next round.
	void EndRound(int32 Winner);
	void OnRoundTimeUp();
	void BeginRoundClock();
	FTimerHandle TimerHandle_RoundTime;
	// The map's spawn for a team: a PlayerStart tagged A (team 0) or B (team 1), or null.
	class APlayerStart* FindTeamStart(int32 Team) const;
	void StartNextRound();
	void SpawnBots();

	int32 BotsWanted[2] = { 0, 0 };
	EBotSkill BotSkill = EBotSkill::Medium;
};
