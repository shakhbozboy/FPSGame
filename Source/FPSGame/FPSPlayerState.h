#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "FPSPlayerState.generated.h"

UCLASS()
class FPSGAME_API AFPSPlayerState : public APlayerState
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// 0 = Team A, 1 = Team B, -1 = not assigned yet.
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Team")
	int32 Team = -1;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Team")
	int32 Kills = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Team")
	int32 Deaths = 0;
};
