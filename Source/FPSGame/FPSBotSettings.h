#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "FPSBotSettings.generated.h"

UENUM(BlueprintType)
enum class EBotSkill : uint8
{
	Easy,
	Medium,
	Hard,
	Expert
};

// How well one skill level fights. Every number a bot uses to see, hear, aim and decide lives here.
USTRUCT(BlueprintType)
struct FBotSkillProfile
{
	GENERATED_BODY()

	// --- Senses
	// How far it can see (cm) and its field of view (full angle, degrees).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Senses")
	float SightRange = 4000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Senses")
	float FieldOfView = 100.f;

	// Hearing range for a loudness-1 sound (a gunshot); quieter sounds carry less far (footsteps ~0.3).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Senses")
	float HearingRange = 4000.f;

	// Reacts to footsteps and reloads, not only to gunfire and explosions.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Senses")
	bool bHearsQuietSounds = true;

	// Seconds an enemy stays "known" after it was last seen or heard.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Senses")
	float MemorySeconds = 6.f;

	// --- Aim
	// Delay between first seeing an enemy and the first shot.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float ReactionTime = 0.5f;

	// Aim error right after acquiring a target (degrees); it settles to SettledAimError over AimSettleTime.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float InitialAimError = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float SettledAimError = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float AimSettleTime = 0.8f;

	// Fastest turn (degrees per second).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float TurnSpeed = 300.f;

	// Fires once the aim is within this many degrees of the target.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float FireTolerance = 4.f;

	// Chance to aim for the head instead of the chest (re-rolled for each new target).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float HeadshotChance = 0.1f;

	// Automatic weapons: length of a burst at range, and the pause between bursts (seconds).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float BurstLength = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float BurstPause = 0.3f;

	// Beyond this distance automatic weapons fire in bursts; closer, they spray.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Aim")
	float SprayDistance = 800.f;

	// --- Tactics
	// Seconds between decisions (lower = quicker to change plans).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	float ThinkInterval = 0.2f;

	// Strafes side to side while shooting.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	bool bStrafes = true;

	// Stops before each shot (moving ruins accuracy, as for players).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	bool bStopsToShoot = false;

	// Chance per engagement to crouch while shooting.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	float CrouchChance = 0.1f;

	// Hides when health drops to this (0 = never), and while reloading in a fight.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	float RetreatHealth = 30.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	bool bUsesCover = true;

	// Chance to throw a grenade at an enemy that went behind cover.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	float GrenadeChance = 0.2f;

	// Switches to the knife when this close (cm; 0 = never), and to the pistol instead of reloading mid-fight.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	float KnifeDistance = 150.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	bool bSwitchesToPistol = false;

	// Sneaks (walks silently) when investigating a sound, instead of running at it.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	bool bSneaks = false;

	// Chance, when an enemy was lost, to circle around to its position instead of walking straight in.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	float FlankChance = 0.1f;

	// Goes to help when a teammate is shooting nearby.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tactics")
	bool bHelpsTeammates = true;
};

// Bot tuning: one profile per skill level, plus names and roaming. Assign a custom asset on the game mode
// (BotSettings) to change it; without one the defaults below are used.
UCLASS(BlueprintType)
class FPSGAME_API UFPSBotSettings : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UFPSBotSettings();

	const FBotSkillProfile& GetProfile(EBotSkill Skill) const
	{
		switch (Skill)
		{
		case EBotSkill::Easy: return Easy;
		case EBotSkill::Hard: return Hard;
		case EBotSkill::Expert: return Expert;
		default: return Medium;
		}
	}

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Skill")
	FBotSkillProfile Easy;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Skill")
	FBotSkillProfile Medium;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Skill")
	FBotSkillProfile Hard;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Skill")
	FBotSkillProfile Expert;

	// Names given to bots in order ("Bot " + name).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bots")
	TArray<FString> Names;

	// Most bots per team the menu allows.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bots", meta = (ClampMin = "0"))
	int32 MaxPerTeam = 5;

	// Roaming: how far from the map centre bots pick places to go (cm), and how far they look for cover.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float RoamRadius = 3000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float CoverSearchRadius = 1500.f;

	// Cover candidates tested per search (each costs a couple of traces).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "4"))
	int32 CoverSamples = 24;

	// Gives up on a destination when it moved less than this (cm) in StuckSeconds.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float StuckDistance = 60.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float StuckSeconds = 2.f;

	// Bots that stop to shoot wait until slower than this (cm/s), like a player counter-strafing.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float StoppedSpeed = 110.f;

	// Strafing: how long one direction lasts (random between these, seconds), and how far ahead it checks the floor.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	FVector2D StrafeSeconds = FVector2D(0.4f, 1.2f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float StrafeProbe = 150.f;

	// Grenades are thrown at targets between these distances (cm).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapons")
	float GrenadeMinDistance = 700.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapons")
	float GrenadeMaxDistance = 2500.f;

	// Sniper rifles are preferred beyond this distance, shotguns inside ShotgunDistance.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapons")
	float SniperDistance = 2000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapons")
	float ShotgunDistance = 700.f;

	// Reloads when out of a fight and the magazine is below this fraction.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapons", meta = (ClampMin = "0", ClampMax = "1"))
	float ReloadBelowFraction = 0.4f;
};
