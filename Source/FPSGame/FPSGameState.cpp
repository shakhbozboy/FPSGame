#include "FPSGameState.h"
#include "Net/UnrealNetwork.h"

void AFPSGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AFPSGameState, TeamAScore);
	DOREPLIFETIME(AFPSGameState, TeamBScore);
	DOREPLIFETIME(AFPSGameState, TeamARounds);
	DOREPLIFETIME(AFPSGameState, TeamBRounds);
	DOREPLIFETIME(AFPSGameState, RoundsToWin);
	DOREPLIFETIME(AFPSGameState, RoundNumber);
	DOREPLIFETIME(AFPSGameState, RoundWinner);
	DOREPLIFETIME(AFPSGameState, MatchWinner);
	DOREPLIFETIME(AFPSGameState, RoundEndsAt);
	DOREPLIFETIME(AFPSGameState, NextRoundAt);
}
