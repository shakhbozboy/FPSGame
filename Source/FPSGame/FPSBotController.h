#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "Perception/AIPerceptionTypes.h"
#include "FPSBotSettings.h"
#include "FPSBotController.generated.h"

class AFPSCharacter;
class AFPSWeapon;
class UAIPerceptionComponent;
class UAISenseConfig_Sight;
class UAISenseConfig_Hearing;

UENUM()
enum class EBotMode : uint8
{
	Roam,        // nothing known: move around the map
	Investigate, // heard something: go and look
	Engage,      // enemy in sight: fight
	Search,      // enemy lost: go to where it was last known
	Retreat,     // hurt or reloading: get to cover, then hold the angle
	Grenade      // throwing a grenade at an enemy behind cover
};

// A CPU player. Sees and hears through AI perception, then fights through the same character "buttons"
// a player uses (all weapons, scope, knife, grenades). How well it does that comes from a skill profile.
UCLASS()
class FPSGAME_API AFPSBotController : public AAIController
{
	GENERATED_BODY()

public:
	AFPSBotController();

	// Called by the game mode right after spawning, before the first pawn.
	void InitBot(EBotSkill InSkill, const UFPSBotSettings* InSettings);
	EBotSkill GetSkill() const { return Skill; }
	EBotMode GetMode() const { return Mode; }

	virtual void Tick(float DeltaSeconds) override;
	// Aim is turned here every frame at the profile's turn speed (no instant snapping).
	virtual void UpdateControlRotation(float DeltaTime, bool bUpdatePawn = true) override;

protected:
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;

	UPROPERTY(VisibleAnywhere, Category = "AI")
	TObjectPtr<UAIPerceptionComponent> Perception;

	UPROPERTY()
	TObjectPtr<UAISenseConfig_Sight> SightConfig;

	UPROPERTY()
	TObjectPtr<UAISenseConfig_Hearing> HearingConfig;

	UFUNCTION()
	void OnTargetPerceived(AActor* Actor, FAIStimulus Stimulus);

private:
	AFPSCharacter* Me() const;
	bool IsEnemy(const AActor* Actor) const;
	bool IsTeammate(const AActor* Actor) const;
	void ApplySkill();
	void ResetState();

	// --- Thinking (every ThinkInterval)
	void Think();
	void UpdateEnemy();
	void ThinkEngage();
	void ThinkRetreat();
	void ThinkSearch();
	void ThinkInvestigate();
	void ThinkRoam();
	void ThinkGrenade();
	void SetMode(EBotMode NewMode);

	// --- Weapons
	int32 FindSlot(TFunctionRef<bool(const AFPSWeapon*)> Predicate) const;
	bool HasAmmo(const AFPSWeapon* Weapon) const;
	int32 ChooseGunSlot(float Distance) const;
	int32 FindPistolSlot() const;
	void EquipIfNeeded(int32 Slot);
	void ManageReload(bool bInFight);
	bool StartGrenadeThrow(const FVector& Target);

	// --- Every frame
	void UpdateTrigger(float DeltaSeconds);
	void UpdateMovementInput(float DeltaSeconds);
	void UpdateStuck();
	void SetTrigger(bool bDown);
	bool HasClearShot(const FVector& Eye, const FVector& Target) const;

	// --- Movement and places
	bool MoveToPoint(const FVector& Goal, bool bWalk);
	bool FindCover(const FVector& ThreatEye, FVector& OutPoint) const;
	bool FindRoamPoint(FVector& OutPoint) const;
	bool IsPointHiddenFrom(const FVector& ThreatEye, const FVector& Point) const;

	UPROPERTY(Transient)
	TObjectPtr<const UFPSBotSettings> Settings;

	EBotSkill Skill = EBotSkill::Medium;
	FBotSkillProfile P;

	EBotMode Mode = EBotMode::Roam;
	double ModeStartTime = 0.0;
	double NextThinkTime = 0.0;

	// Current enemy: seen now, or remembered.
	TWeakObjectPtr<AFPSCharacter> Enemy;
	bool bEnemyVisible = false;
	FVector EnemyLastPos = FVector::ZeroVector;
	double EnemyLastSeenTime = -1000.0;
	double AcquireTime = -1000.0; // when it (re)appeared: reaction time and aim settle count from here
	bool bAimHead = false;
	bool bGrenadeRolledForLoss = false;
	bool bFlankThisSearch = false;
	bool bCrouchThisFight = false;

	// Last interesting sound.
	FVector NoisePos = FVector::ZeroVector;
	double NoiseTime = -1000.0;
	bool bNoiseIsFight = false;

	// Aim: where it wants to look, plus a wandering error that shrinks as it settles on a target.
	FRotator DesiredRotation = FRotator::ZeroRotator;
	FVector2D AimError = FVector2D::ZeroVector;
	FVector2D AimErrorTarget = FVector2D::ZeroVector;
	double NextAimErrorTime = 0.0;
	bool bWantsFire = false;
	bool bAimAligned = false;

	// Trigger.
	bool bTriggerDown = false;
	double TriggerReleaseTime = 0.0;
	double NextBurstTime = 0.0;

	// Strafing and holding still.
	float StrafeDir = 1.f;
	double NextStrafeFlipTime = 0.0;
	bool bHoldStill = false;

	// Path following / stuck detection.
	bool bMoving = false;
	FVector MoveGoal = FVector::ZeroVector;
	FVector ProgressPos = FVector::ZeroVector;
	double ProgressTime = 0.0;
	FVector CoverPoint = FVector::ZeroVector;
	bool bInCover = false;

	// Grenade throw in steps: equip -> aim -> pull pin -> release -> back to the gun.
	int32 GrenadeStep = 0;
	double GrenadeStepTime = 0.0;
	FVector GrenadeTarget = FVector::ZeroVector;
	int32 SlotBeforeGrenade = INDEX_NONE;
	FRotator GrenadeAim = FRotator::ZeroRotator;
	double NextStatusLogTime = 0.0;
};
