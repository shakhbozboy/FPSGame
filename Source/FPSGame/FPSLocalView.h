#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "Perception/AISense_Hearing.h"

// A human playing this pawn on this machine (first-person view, 2D sounds, own HUD).
// Bots are "locally controlled" on the server too, but nobody is looking through their eyes.
inline bool FPSIsLocalHuman(const APawn* Pawn)
{
	return Pawn && Pawn->IsLocallyControlled() && Pawn->IsPlayerControlled();
}

// 2D sound for the player who caused it (their own shot, reload, pin pull...). Context is the pawn or
// something it owns (its weapon). Nothing plays for bots: others hear them through the 3D remote paths.
inline void FPSPlayOwnerSound2D(const AActor* Context, USoundBase* Sound, float Volume = 1.f, float Pitch = 1.f)
{
	const APawn* Pawn = Cast<APawn>(Context);
	if (!Pawn && Context)
	{
		Pawn = Cast<APawn>(Context->GetOwner());
	}
	if (Sound && FPSIsLocalHuman(Pawn))
	{
		UGameplayStatics::PlaySound2D(Context, Sound, Volume, Pitch);
	}
}

// What a sound means to a bot listening for it (AI hearing). Loudness scales the listener's hearing range.
namespace FPSNoise
{
	inline const FName Gunshot(TEXT("Gunshot"));
	inline const FName Footstep(TEXT("Footstep"));
	inline const FName Reload(TEXT("Reload"));
	inline const FName Explosion(TEXT("Explosion"));
	inline const FName Knife(TEXT("Knife"));

	// Server only: bots hear it (no audio by itself).
	inline void Report(AActor* Instigator, const FVector& Location, float Loudness, FName Tag)
	{
		if (Instigator && Instigator->HasAuthority() && Instigator->GetWorld())
		{
			UAISense_Hearing::ReportNoiseEvent(Instigator->GetWorld(), Location, Loudness, Instigator, 0.f, Tag);
		}
	}
}
