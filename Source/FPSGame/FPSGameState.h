#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "FPSGameState.generated.h"

UCLASS()
class FPSGAME_API AFPSGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// Kills scored by Team A and Team B.
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Team")
	int32 TeamAScore = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Team")
	int32 TeamBScore = 0;

	// Rounds won by Team A / B this match; the first to RoundsToWin wins the match.
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	int32 TeamARounds = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	int32 TeamBRounds = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	int32 RoundsToWin = 8;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	int32 RoundNumber = 1;

	// Winner of the round just ended (0 A, 1 B, 2 draw), -1 while a round is being played.
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	int32 RoundWinner = -1;

	// Team that won the match (0 / 1), -1 until someone reaches RoundsToWin.
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	int32 MatchWinner = -1;

	// Server times (GetServerWorldTimeSeconds): when the running round runs out of time, and when the
	// next round starts during the break.
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	float RoundEndsAt = 0.f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Match")
	float NextRoundAt = 0.f;
};
