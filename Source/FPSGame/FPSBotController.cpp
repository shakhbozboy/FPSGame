#include "FPSBotController.h"
#include "FPSCharacter.h"
#include "FPSWeapon.h"
#include "FPSGameMode.h"
#include "FPSPlayerState.h"
#include "FPSLocalView.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "Perception/AISense_Hearing.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"

namespace
{
	double Now(const UWorld* World) { return World ? World->GetTimeSeconds() : 0.0; }

	float AngleBetween(const FRotator& A, const FRotator& B)
	{
		const float Dot = FVector::DotProduct(A.Vector(), B.Vector());
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Dot, -1.f, 1.f)));
	}

	// Kinds of gun, from what the weapon can do (no hardcoded names).
	bool IsSniper(const AFPSWeapon* W) { return W && !W->IsMelee() && !W->IsThrowable() && W->GetNumZoomLevels() > 0; }
	bool IsShotgun(const AFPSWeapon* W) { return W && !W->IsMelee() && !W->IsThrowable() && W->GetPelletsPerShot() > 1; }
	bool IsGun(const AFPSWeapon* W) { return W && !W->IsMelee() && !W->IsThrowable(); }
	bool IsPistol(const AFPSWeapon* W) { return IsGun(W) && !W->IsAutomatic() && !IsSniper(W) && !IsShotgun(W); }
}

AFPSBotController::AFPSBotController()
{
	PrimaryActorTick.bCanEverTick = true;
	bWantsPlayerState = true; // a team, a name and a score like any player
	bSetControlRotationFromPawnOrientation = false;

	Perception = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("Perception"));
	SightConfig = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("SightConfig"));
	HearingConfig = CreateDefaultSubobject<UAISenseConfig_Hearing>(TEXT("HearingConfig"));
	for (FAISenseAffiliationFilter* Filter : { &SightConfig->DetectionByAffiliation, &HearingConfig->DetectionByAffiliation })
	{
		// Teams are this game's own (AFPSPlayerState::Team); everything is perceived and filtered here.
		Filter->bDetectEnemies = Filter->bDetectNeutrals = Filter->bDetectFriendlies = true;
	}
	Perception->ConfigureSense(*SightConfig);
	Perception->ConfigureSense(*HearingConfig);
	Perception->SetDominantSense(UAISense_Sight::StaticClass());
	SetPerceptionComponent(*Perception);
}

void AFPSBotController::InitBot(EBotSkill InSkill, const UFPSBotSettings* InSettings)
{
	Skill = InSkill;
	Settings = InSettings ? InSettings : GetDefault<UFPSBotSettings>();
	ApplySkill();
}

void AFPSBotController::ApplySkill()
{
	if (!Settings)
	{
		Settings = GetDefault<UFPSBotSettings>();
	}
	P = Settings->GetProfile(Skill);
	SightConfig->SightRadius = P.SightRange;
	SightConfig->LoseSightRadius = P.SightRange * 1.15f;
	SightConfig->PeripheralVisionAngleDegrees = P.FieldOfView * 0.5f;
	SightConfig->SetMaxAge(P.MemorySeconds);
	HearingConfig->HearingRange = P.HearingRange;
	HearingConfig->SetMaxAge(P.MemorySeconds);
	Perception->ConfigureSense(*SightConfig);
	Perception->ConfigureSense(*HearingConfig);
	Perception->OnTargetPerceptionUpdated.RemoveDynamic(this, &AFPSBotController::OnTargetPerceived);
	Perception->OnTargetPerceptionUpdated.AddDynamic(this, &AFPSBotController::OnTargetPerceived);
}

AFPSCharacter* AFPSBotController::Me() const
{
	return Cast<AFPSCharacter>(GetPawn());
}

void AFPSBotController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	ApplySkill();
	ResetState();
	if (InPawn)
	{
		DesiredRotation = InPawn->GetActorRotation();
		SetControlRotation(DesiredRotation);
	}
}

void AFPSBotController::OnUnPossess()
{
	SetTrigger(false);
	Super::OnUnPossess();
}

void AFPSBotController::ResetState()
{
	Mode = EBotMode::Roam;
	ModeStartTime = Now(GetWorld());
	Enemy.Reset();
	bEnemyVisible = false;
	EnemyLastSeenTime = NoiseTime = AcquireTime = -1000.0;
	bTriggerDown = false;
	bMoving = false;
	bInCover = false;
	GrenadeStep = 0;
	SlotBeforeGrenade = INDEX_NONE;
	NextThinkTime = Now(GetWorld()) + FMath::FRandRange(0.f, P.ThinkInterval); // bots don't all think on the same frame
}

bool AFPSBotController::IsTeammate(const AActor* Actor) const
{
	const APawn* OtherPawn = Cast<APawn>(Actor);
	if (!OtherPawn && Actor)
	{
		OtherPawn = Cast<APawn>(Actor->GetOwner()); // a grenade belongs to whoever threw it
	}
	return OtherPawn && AFPSGameMode::AreTeammates(this, OtherPawn->GetController());
}

bool AFPSBotController::IsEnemy(const AActor* Actor) const
{
	const AFPSCharacter* Char = Cast<AFPSCharacter>(Actor);
	return Char && Char != GetPawn() && !Char->IsDead() && Char->GetController() && !IsTeammate(Char);
}

void AFPSBotController::OnTargetPerceived(AActor* Actor, FAIStimulus Stimulus)
{
	AFPSCharacter* Self = Me();
	if (!Self || Self->IsDead() || !Stimulus.WasSuccessfullySensed() || Stimulus.Type != UAISense::GetSenseID<UAISense_Hearing>())
	{
		return; // sight is polled in Think; only sounds are handled as events
	}
	if (Actor == Self || (Actor && Actor->GetOwner() == Self))
	{
		return; // own shots and own grenades
	}
	const bool bQuiet = Stimulus.Tag == FPSNoise::Footstep || Stimulus.Tag == FPSNoise::Reload;
	if (bQuiet && !P.bHearsQuietSounds)
	{
		return;
	}
	const bool bFromTeammate = IsTeammate(Actor);
	if (bFromTeammate && !(P.bHelpsTeammates && Stimulus.Tag == FPSNoise::Gunshot))
	{
		return; // teammates' steps and reloads are not interesting; their gunfire means a fight to help with
	}
	NoisePos = Stimulus.StimulusLocation;
	NoiseTime = Now(GetWorld());
	bNoiseIsFight = bFromTeammate;
	// A heard enemy is a known enemy (not yet seen): good enough to search for.
	if (!bFromTeammate && IsEnemy(Actor) && !bEnemyVisible)
	{
		Enemy = Cast<AFPSCharacter>(Actor);
		EnemyLastPos = NoisePos;
		EnemyLastSeenTime = FMath::Max(EnemyLastSeenTime, NoiseTime - P.MemorySeconds * 0.5);
	}
}

// ---------------------------------------------------------------- frame

void AFPSBotController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AFPSCharacter* Self = Me();
	if (!Self || Self->IsDead())
	{
		SetTrigger(false);
		return;
	}
	if (Now(GetWorld()) >= NextThinkTime)
	{
		NextThinkTime = Now(GetWorld()) + P.ThinkInterval;
		Think();
	}
	UpdateTrigger(DeltaSeconds);
	UpdateMovementInput(DeltaSeconds);
	UpdateStuck();
	if (Now(GetWorld()) >= NextStatusLogTime)
	{
		NextStatusLogTime = Now(GetWorld()) + 5.0;
		UE_LOG(LogTemp, Log, TEXT("[BOT] %s %s at %s speed %.0f hp %.0f weapon %s"), (PlayerState ? *PlayerState->GetPlayerName() : TEXT("?")), *UEnum::GetValueAsString(Mode),
			*Self->GetActorLocation().ToCompactString(), Self->GetVelocity().Size2D(), Self->GetCurrentHealth(),
			Self->GetCurrentWeapon() ? *Self->GetCurrentWeapon()->GetWeaponName().ToString() : TEXT("-"));
	}
}

void AFPSBotController::UpdateControlRotation(float DeltaTime, bool bUpdatePawn)
{
	const double T = Now(GetWorld());
	// The aim error wanders to a new random offset now and then (bigger right after acquiring a target).
	const float Settle = FMath::Clamp(float(T - AcquireTime) / FMath::Max(P.AimSettleTime, 0.01f), 0.f, 1.f);
	const float ErrorDeg = FMath::Lerp(P.InitialAimError, P.SettledAimError, Settle);
	if (T >= NextAimErrorTime)
	{
		NextAimErrorTime = T + FMath::FRandRange(0.25f, 0.6f);
		AimErrorTarget = FVector2D(FMath::FRandRange(-1.f, 1.f), FMath::FRandRange(-1.f, 1.f)) * ErrorDeg;
	}
	AimError = FMath::Vector2DInterpTo(AimError, AimErrorTarget, DeltaTime, 4.f);

	const FRotator Wanted = (DesiredRotation + FRotator(AimError.X, AimError.Y, 0.f)).GetNormalized();
	const FRotator Current = GetControlRotation().GetNormalized();
	const FRotator NewRotation = FMath::RInterpConstantTo(Current, Wanted, DeltaTime, P.TurnSpeed).GetNormalized();
	bAimAligned = AngleBetween(NewRotation, Wanted) <= P.FireTolerance;
	SetControlRotation(NewRotation);
	if (bUpdatePawn && GetPawn())
	{
		GetPawn()->FaceRotation(NewRotation, DeltaTime);
	}
}

// ---------------------------------------------------------------- thinking

void AFPSBotController::SetMode(EBotMode NewMode)
{
	if (Mode != NewMode)
	{
		UE_LOG(LogTemp, Log, TEXT("[BOT] %s %s -> %s"), (PlayerState ? *PlayerState->GetPlayerName() : TEXT("?")), *UEnum::GetValueAsString(Mode), *UEnum::GetValueAsString(NewMode));
		Mode = NewMode;
		ModeStartTime = Now(GetWorld());
		bInCover = false;
	}
}

void AFPSBotController::UpdateEnemy()
{
	AFPSCharacter* Self = Me();
	TArray<AActor*> Seen;
	Perception->GetCurrentlyPerceivedActors(UAISense_Sight::StaticClass(), Seen);
	AFPSCharacter* Best = nullptr;
	float BestScore = TNumericLimits<float>::Max();
	for (AActor* Actor : Seen)
	{
		AFPSCharacter* Char = Cast<AFPSCharacter>(Actor);
		if (!IsEnemy(Char))
		{
			continue;
		}
		// Closest first; the current target gets a bonus so it doesn't flick between enemies.
		float Score = FVector::Dist(Self->GetActorLocation(), Char->GetActorLocation());
		if (Char == Enemy.Get())
		{
			Score *= 0.7f;
		}
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Char;
		}
	}
	const double T = Now(GetWorld());
	if (Best)
	{
		if (!bEnemyVisible || Best != Enemy.Get())
		{
			AcquireTime = T; // reaction time and aim settling start now
			bAimHead = FMath::FRand() < P.HeadshotChance;
			bCrouchThisFight = FMath::FRand() < P.CrouchChance;
		}
		Enemy = Best;
		bEnemyVisible = true;
		EnemyLastPos = Best->GetActorLocation();
		EnemyLastSeenTime = T;
		bGrenadeRolledForLoss = false;
	}
	else
	{
		if (bEnemyVisible)
		{
			bFlankThisSearch = FMath::FRand() < P.FlankChance;
		}
		bEnemyVisible = false;
		if (Enemy.IsValid() && (Enemy->IsDead() || T - EnemyLastSeenTime > P.MemorySeconds))
		{
			Enemy.Reset();
		}
	}
}

void AFPSBotController::Think()
{
	AFPSCharacter* Self = Me();
	UpdateEnemy();
	bWantsFire = false;
	bHoldStill = false;

	if (Mode == EBotMode::Grenade)
	{
		ThinkGrenade();
		return;
	}
	const double T = Now(GetWorld());
	const bool bKnown = Enemy.IsValid() && T - EnemyLastSeenTime <= P.MemorySeconds;
	const bool bHurt = P.RetreatHealth > 0.f && Self->GetCurrentHealth() <= P.RetreatHealth;

	if (bEnemyVisible)
	{
		if (P.bUsesCover && bHurt && Mode != EBotMode::Retreat)
		{
			FVector Cover;
			if (FindCover(Enemy->GetEyeLocation(), Cover))
			{
				CoverPoint = Cover;
				SetMode(EBotMode::Retreat);
			}
		}
		if (Mode == EBotMode::Retreat)
		{
			ThinkRetreat();
		}
		else
		{
			SetMode(EBotMode::Engage);
			ThinkEngage();
		}
	}
	else if (Mode == EBotMode::Retreat && T - ModeStartTime < P.MemorySeconds)
	{
		ThinkRetreat(); // hold the corner from cover for a while
	}
	else if (bKnown)
	{
		// Lost it: maybe a grenade where it went, otherwise go and find it.
		const float Dist = FVector::Dist(Self->GetActorLocation(), EnemyLastPos);
		if (!bGrenadeRolledForLoss && T - EnemyLastSeenTime > 0.6)
		{
			bGrenadeRolledForLoss = true;
			if (FMath::FRand() < P.GrenadeChance && Dist >= Settings->GrenadeMinDistance && Dist <= Settings->GrenadeMaxDistance
				&& StartGrenadeThrow(EnemyLastPos))
			{
				return;
			}
		}
		SetMode(EBotMode::Search);
		ThinkSearch();
	}
	else if (T - NoiseTime < P.MemorySeconds)
	{
		SetMode(EBotMode::Investigate);
		ThinkInvestigate();
	}
	else
	{
		SetMode(EBotMode::Roam);
		ThinkRoam();
	}
	if (Mode != EBotMode::Engage)
	{
		ManageReload(false);
	}
}

void AFPSBotController::ThinkEngage()
{
	AFPSCharacter* Self = Me();
	AFPSCharacter* Target = Enemy.Get();
	const FVector Eye = Self->GetEyeLocation();
	const FVector AimPoint = Target->GetAimPoint(bAimHead);
	const float Dist = FVector::Dist(Self->GetActorLocation(), Target->GetActorLocation());
	DesiredRotation = (AimPoint - Eye).Rotation();

	// Knife up close (and stab from behind).
	const int32 KnifeSlot = FindSlot([](const AFPSWeapon* W) { return W->IsMelee(); });
	if (P.KnifeDistance > 0.f && Dist < P.KnifeDistance && KnifeSlot != INDEX_NONE)
	{
		EquipIfNeeded(KnifeSlot);
		if (bMoving)
		{
			StopMovement();
			bMoving = false;
		}
		MoveToActor(Target, 40.f, true, true, true);
		bMoving = true;
		if (Self->GetCurrentWeapon() && Self->GetCurrentWeapon()->IsMelee() && bAimAligned && Now(GetWorld()) - AcquireTime >= P.ReactionTime)
		{
			const bool bBehind = FVector::DotProduct(Target->GetActorForwardVector(), Self->GetActorForwardVector()) > 0.5f;
			const bool bStab = bBehind && Skill >= EBotSkill::Hard;
			(bStab ? Self->BotPressSecondary(true) : Self->BotPressPrimary(true));
			(bStab ? Self->BotPressSecondary(false) : Self->BotPressPrimary(false));
		}
		return;
	}

	ManageReload(true);
	if (Mode != EBotMode::Engage)
	{
		return; // ManageReload sent it to cover
	}
	AFPSWeapon* Weapon = Self->GetCurrentWeapon();
	const int32 Wanted = ChooseGunSlot(Dist);
	if (Wanted != INDEX_NONE && (!Weapon || !Weapon->IsReloading()))
	{
		EquipIfNeeded(Wanted);
		Weapon = Self->GetCurrentWeapon();
	}
	if (!IsGun(Weapon))
	{
		return;
	}
	// Scoped rifles are useless unscoped at range.
	if (IsSniper(Weapon) && !Self->IsScoped() && Dist > Settings->ShotgunDistance)
	{
		Self->BotPressSecondary(true);
		Self->BotPressSecondary(false);
	}

	// Close the distance when the gun wants it (shotgun far away); otherwise stand and fight.
	const bool bTooFar = (IsShotgun(Weapon) && Dist > Settings->ShotgunDistance) || Dist > P.SightRange * 0.8f;
	if (bTooFar && Skill != EBotSkill::Easy)
	{
		MoveToPoint(Target->GetActorLocation(), false);
	}
	else if (bMoving)
	{
		StopMovement();
		bMoving = false;
	}
	if (bCrouchThisFight && !bMoving)
	{
		Self->Crouch();
	}
	else
	{
		Self->UnCrouch();
	}
	bWantsFire = Now(GetWorld()) - AcquireTime >= P.ReactionTime;
	bHoldStill = P.bStopsToShoot && bWantsFire;
}

void AFPSBotController::ThinkRetreat()
{
	AFPSCharacter* Self = Me();
	Self->UnCrouch();
	const float ToCover = FVector::Dist2D(Self->GetActorLocation(), CoverPoint);
	if (!bInCover && ToCover > 120.f)
	{
		MoveToPoint(CoverPoint, false);
	}
	else
	{
		bInCover = true;
		if (bMoving)
		{
			StopMovement();
			bMoving = false;
		}
		// In cover: reload, crouch and hold the angle the enemy will come from.
		ManageReload(false);
		Self->Crouch();
	}
	if (Enemy.IsValid())
	{
		const FVector Look = bEnemyVisible ? Enemy->GetAimPoint(bAimHead) : EnemyLastPos + FVector(0.f, 0.f, 60.f);
		DesiredRotation = (Look - Self->GetEyeLocation()).Rotation();
		// Shoot back if it shows itself (only with a loaded gun).
		const AFPSWeapon* Weapon = Self->GetCurrentWeapon();
		bWantsFire = bEnemyVisible && IsGun(Weapon) && Weapon->GetCurrentAmmo() > 0 && Now(GetWorld()) - AcquireTime >= P.ReactionTime;
		bHoldStill = bInCover;
	}
}

void AFPSBotController::ThinkSearch()
{
	AFPSCharacter* Self = Me();
	Self->UnCrouch();
	FVector Goal = EnemyLastPos;
	const FVector ToEnemy = (EnemyLastPos - Self->GetActorLocation()).GetSafeNormal2D();
	if (bFlankThisSearch && FVector::Dist2D(Self->GetActorLocation(), EnemyLastPos) > 900.f)
	{
		// Come in from the side instead of walking straight down its sights.
		const FVector Side = FVector::CrossProduct(ToEnemy, FVector::UpVector) * (FMath::RandBool() ? 1.f : -1.f);
		Goal = EnemyLastPos + Side * 700.f - ToEnemy * 300.f;
	}
	if (!MoveToPoint(Goal, P.bSneaks) && Goal != EnemyLastPos)
	{
		MoveToPoint(EnemyLastPos, P.bSneaks);
	}
	// Pre-aim where it was last seen (good bots), or just look where it is going.
	const FVector Look = Skill >= EBotSkill::Hard ? EnemyLastPos + FVector(0.f, 0.f, 60.f) : Self->GetActorLocation() + Self->GetVelocity().GetSafeNormal2D() * 500.f + FVector(0.f, 0.f, 60.f);
	DesiredRotation = (Look - Self->GetEyeLocation()).Rotation();
	if (FVector::Dist2D(Self->GetActorLocation(), EnemyLastPos) < 150.f)
	{
		Enemy.Reset(); // reached the spot and nobody is there
	}
}

void AFPSBotController::ThinkInvestigate()
{
	AFPSCharacter* Self = Me();
	Self->UnCrouch();
	// Teammate in a fight: run to help. Unknown sound: sneak if skilled.
	MoveToPoint(NoisePos, P.bSneaks && !bNoiseIsFight);
	DesiredRotation = (NoisePos + FVector(0.f, 0.f, 60.f) - Self->GetEyeLocation()).Rotation();
	if (FVector::Dist2D(Self->GetActorLocation(), NoisePos) < 200.f)
	{
		// Arrived: look around once, then forget it.
		DesiredRotation.Yaw += 120.f * FMath::Sin(float(Now(GetWorld()) - ModeStartTime));
		if (Now(GetWorld()) - ModeStartTime > 3.0)
		{
			NoiseTime = -1000.0;
		}
	}
}

void AFPSBotController::ThinkRoam()
{
	AFPSCharacter* Self = Me();
	Self->UnCrouch();
	if (!bMoving || GetMoveStatus() != EPathFollowingStatus::Moving)
	{
		FVector Goal;
		if (FindRoamPoint(Goal))
		{
			MoveToPoint(Goal, false);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[BOT] %s found no reachable roam point (nav mesh missing?)"), (PlayerState ? *PlayerState->GetPlayerName() : TEXT("?")));
		}
	}
	// Look where it walks, with an occasional glance to the side.
	const FVector Velocity = Self->GetVelocity().GetSafeNormal2D();
	if (!Velocity.IsNearlyZero())
	{
		DesiredRotation = Velocity.Rotation();
		DesiredRotation.Yaw += 25.f * FMath::Sin(float(Now(GetWorld())) * 0.7f);
		DesiredRotation.Pitch = 0.f;
	}
}

// ---------------------------------------------------------------- grenades

bool AFPSBotController::StartGrenadeThrow(const FVector& Target)
{
	AFPSCharacter* Self = Me();
	const int32 Slot = FindSlot([](const AFPSWeapon* W) { return W->IsThrowable() && W->GetGrenadeCount() != 0; });
	if (!Self || Slot == INDEX_NONE)
	{
		return false;
	}
	SlotBeforeGrenade = Self->GetCurrentSlot();
	GrenadeTarget = Target;
	GrenadeStep = 0;
	GrenadeStepTime = Now(GetWorld());
	if (bMoving)
	{
		StopMovement();
		bMoving = false;
	}
	EquipIfNeeded(Slot);
	SetMode(EBotMode::Grenade);
	return true;
}

void AFPSBotController::ThinkGrenade()
{
	AFPSCharacter* Self = Me();
	AFPSWeapon* Weapon = Self->GetCurrentWeapon();
	const double T = Now(GetWorld());
	auto Finish = [&]()
	{
		Self->BotPressPrimary(false);
		if (SlotBeforeGrenade != INDEX_NONE)
		{
			EquipIfNeeded(SlotBeforeGrenade);
		}
		GrenadeStep = 0;
		SetMode(EBotMode::Search);
	};
	if (bEnemyVisible && GrenadeStep < 2)
	{
		Finish(); // it came back into view: fight instead
		return;
	}
	if (!Weapon || !Weapon->IsThrowable() || T - GrenadeStepTime > 4.0)
	{
		Finish();
		return;
	}
	switch (GrenadeStep)
	{
	case 0: // wait for the draw, then work out the throw
		if (Weapon->GetGrenadeState() == EGrenadeState::Idle)
		{
			// Try pitches and keep the one whose predicted arc lands nearest the target.
			const FVector Eye = Self->GetEyeLocation();
			const float Yaw = (GrenadeTarget - Eye).Rotation().Yaw;
			const FRotator Saved = GetControlRotation();
			float BestError = TNumericLimits<float>::Max();
			for (float Pitch = -10.f; Pitch <= 60.f; Pitch += 2.5f)
			{
				const FRotator Try(Pitch, Yaw, 0.f);
				SetControlRotation(Try);
				FVector Start, Velocity;
				Weapon->ComputeThrow(EGrenadeThrowMode::Strong, Start, Velocity);
				FPredictProjectilePathParams Params(4.f, Start, Velocity, 3.f, ECC_Visibility, Self);
				Params.OverrideGravityZ = GetWorld()->GetGravityZ() * Weapon->GetGrenadeData()->GravityScale;
				FPredictProjectilePathResult Result;
				UGameplayStatics::PredictProjectilePath(this, Params, Result);
				const FVector Land = Result.HitResult.bBlockingHit ? Result.HitResult.ImpactPoint : Result.LastTraceDestination.Location;
				const float Error = FVector::Dist2D(Land, GrenadeTarget);
				if (Error < BestError)
				{
					BestError = Error;
					GrenadeAim = Try;
				}
			}
			SetControlRotation(Saved);
			DesiredRotation = GrenadeAim;
			GrenadeStep = 1;
			GrenadeStepTime = T;
		}
		break;
	case 1: // turn to the throw, then pull the pin
		DesiredRotation = GrenadeAim;
		if (AngleBetween(GetControlRotation(), GrenadeAim) < 2.f || T - GrenadeStepTime > 1.0)
		{
			AimErrorTarget = AimError = FVector2D::ZeroVector;
			Self->BotPressPrimary(true);
			GrenadeStep = 2;
			GrenadeStepTime = T;
		}
		break;
	case 2: // pin out: let go to throw
		DesiredRotation = GrenadeAim;
		if (Weapon->GetGrenadeState() == EGrenadeState::Holding)
		{
			Self->BotPressPrimary(false);
			UE_LOG(LogTemp, Log, TEXT("[BOT] %s throws a grenade at %s"), (PlayerState ? *PlayerState->GetPlayerName() : TEXT("?")), *GrenadeTarget.ToString());
			GrenadeStep = 3;
			GrenadeStepTime = T;
		}
		break;
	default: // thrown: back to the gun once the arm has recovered
		if (Weapon->GetGrenadeState() == EGrenadeState::Draw || Weapon->GetGrenadeState() == EGrenadeState::Idle || T - GrenadeStepTime > 1.2)
		{
			Finish();
		}
		break;
	}
}

// ---------------------------------------------------------------- weapons

int32 AFPSBotController::FindSlot(TFunctionRef<bool(const AFPSWeapon*)> Predicate) const
{
	const AFPSCharacter* Self = Me();
	for (int32 i = 0; Self && i < Self->GetNumWeapons(); ++i)
	{
		const AFPSWeapon* W = Self->GetWeaponInSlot(i);
		if (W && Predicate(W))
		{
			return i;
		}
	}
	return INDEX_NONE;
}

bool AFPSBotController::HasAmmo(const AFPSWeapon* Weapon) const
{
	return Weapon && (Weapon->GetCurrentAmmo() > 0 || !Weapon->UsesReserveAmmo() || Weapon->GetReserveAmmo() > 0);
}

int32 AFPSBotController::FindPistolSlot() const
{
	return FindSlot([this](const AFPSWeapon* W) { return IsPistol(W) && W->GetCurrentAmmo() > 0; });
}

int32 AFPSBotController::ChooseGunSlot(float Distance) const
{
	const AFPSCharacter* Self = Me();
	int32 Best = INDEX_NONE;
	float BestScore = 0.f;
	for (int32 i = 0; Self && i < Self->GetNumWeapons(); ++i)
	{
		const AFPSWeapon* W = Self->GetWeaponInSlot(i);
		if (!IsGun(W) || !HasAmmo(W))
		{
			continue;
		}
		float Score = 1.f; // pistol
		if (IsSniper(W))
		{
			Score = Distance > Settings->SniperDistance ? 3.5f : 0.6f;
		}
		else if (IsShotgun(W))
		{
			Score = Distance < Settings->ShotgunDistance ? 3.f : (Distance < Settings->ShotgunDistance * 1.5f ? 1.2f : 0.3f);
		}
		else if (W->IsAutomatic())
		{
			Score = 2.5f;
		}
		if (W->GetCurrentAmmo() == 0)
		{
			Score -= 0.8f; // would need a reload first
		}
		if (W == Self->GetCurrentWeapon())
		{
			Score += 0.3f; // switching costs a draw: only for a clearly better gun
		}
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = i;
		}
	}
	return Best;
}

void AFPSBotController::EquipIfNeeded(int32 Slot)
{
	AFPSCharacter* Self = Me();
	if (Self && Slot != INDEX_NONE && Self->GetCurrentSlot() != Slot)
	{
		SetTrigger(false);
		Self->BotEquipSlot(Slot);
	}
}

void AFPSBotController::ManageReload(bool bInFight)
{
	AFPSCharacter* Self = Me();
	AFPSWeapon* Weapon = Self ? Self->GetCurrentWeapon() : nullptr;
	if (!IsGun(Weapon) || Weapon->IsReloading() || (Weapon->UsesReserveAmmo() && Weapon->GetReserveAmmo() <= 0))
	{
		return;
	}
	const bool bEmpty = Weapon->GetCurrentAmmo() == 0;
	if (!bInFight)
	{
		if (Weapon->GetCurrentAmmo() < Weapon->GetMaxAmmo() * Settings->ReloadBelowFraction)
		{
			SetTrigger(false);
			Self->BotReload();
		}
		return;
	}
	if (!bEmpty)
	{
		return;
	}
	// Empty mid-fight: draw the pistol (quicker than a reload), or get to cover to reload, or reload right here.
	const int32 Pistol = FindPistolSlot();
	if (P.bSwitchesToPistol && Pistol != INDEX_NONE && Pistol != Self->GetCurrentSlot())
	{
		EquipIfNeeded(Pistol);
		return;
	}
	FVector Cover;
	if (P.bUsesCover && Enemy.IsValid() && FindCover(Enemy->GetEyeLocation(), Cover))
	{
		CoverPoint = Cover;
		SetMode(EBotMode::Retreat);
	}
	SetTrigger(false);
	Self->BotReload();
}

// ---------------------------------------------------------------- trigger and movement (every frame)

bool AFPSBotController::HasClearShot(const FVector& Eye, const FVector& Target) const
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BotShot), false, GetPawn());
	FHitResult Hit;
	if (!GetWorld()->LineTraceSingleByChannel(Hit, Eye, Target, ECC_Visibility, Params))
	{
		return true;
	}
	// Never through a teammate; through the enemy (or right next to it) is fine.
	const AActor* HitActor = Hit.GetActor();
	return HitActor == Enemy.Get() || (!IsTeammate(HitActor) && FVector::DistSquared(Hit.ImpactPoint, Target) < FMath::Square(60.f));
}

void AFPSBotController::SetTrigger(bool bDown)
{
	AFPSCharacter* Self = Me();
	if (bTriggerDown != bDown && Self)
	{
		Self->BotPressPrimary(bDown);
	}
	bTriggerDown = bDown;
}

void AFPSBotController::UpdateTrigger(float DeltaSeconds)
{
	AFPSCharacter* Self = Me();
	AFPSWeapon* Weapon = Self->GetCurrentWeapon();
	const double T = Now(GetWorld());
	const bool bStill = !P.bStopsToShoot || Self->GetVelocity().Size2D() <= Settings->StoppedSpeed;
	bool bFire = bWantsFire && bEnemyVisible && Enemy.IsValid() && bAimAligned && bStill && IsGun(Weapon)
		&& !Weapon->IsReloading() && Weapon->GetCurrentAmmo() > 0 && HasClearShot(Self->GetEyeLocation(), Enemy->GetAimPoint(bAimHead));
	if (!bFire)
	{
		SetTrigger(false);
		return;
	}
	const float Dist = FVector::Dist(Self->GetActorLocation(), Enemy->GetActorLocation());
	if (Weapon->IsAutomatic() && Dist <= P.SprayDistance)
	{
		SetTrigger(true); // close: spray
	}
	else if (Weapon->IsAutomatic())
	{
		// At range: controlled bursts.
		if (bTriggerDown && T >= TriggerReleaseTime)
		{
			SetTrigger(false);
			NextBurstTime = T + P.BurstPause;
		}
		else if (!bTriggerDown && T >= NextBurstTime)
		{
			SetTrigger(true);
			TriggerReleaseTime = T + P.BurstLength;
		}
	}
	else
	{
		// Semi-automatic: one press per shot, whenever the gun is ready.
		if (bTriggerDown)
		{
			SetTrigger(false);
		}
		else if (Weapon->GetFireCooldown() <= 0.f)
		{
			SetTrigger(true);
		}
	}
}

void AFPSBotController::UpdateMovementInput(float DeltaSeconds)
{
	AFPSCharacter* Self = Me();
	if (Mode != EBotMode::Engage || bMoving || bHoldStill || !P.bStrafes || !bEnemyVisible)
	{
		return;
	}
	// Side to side while shooting, turning back before running off the walkable area.
	const double T = Now(GetWorld());
	if (T >= NextStrafeFlipTime)
	{
		StrafeDir = FMath::RandBool() ? 1.f : -1.f;
		NextStrafeFlipTime = T + FMath::FRandRange(Settings->StrafeSeconds.X, Settings->StrafeSeconds.Y);
	}
	const FVector Right = FRotationMatrix(FRotator(0.f, GetControlRotation().Yaw, 0.f)).GetUnitAxis(EAxis::Y);
	if (UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
	{
		FNavLocation Probe;
		if (!Nav->ProjectPointToNavigation(Self->GetActorLocation() + Right * StrafeDir * Settings->StrafeProbe, Probe, FVector(50.f, 50.f, 200.f)))
		{
			StrafeDir = -StrafeDir;
		}
	}
	Self->AddMovementInput(Right, StrafeDir);
}

void AFPSBotController::UpdateStuck()
{
	AFPSCharacter* Self = Me();
	const double T = Now(GetWorld());
	if (!bMoving)
	{
		ProgressPos = Self->GetActorLocation();
		ProgressTime = T;
		return;
	}
	if (FVector::Dist2D(Self->GetActorLocation(), ProgressPos) > Settings->StuckDistance)
	{
		ProgressPos = Self->GetActorLocation();
		ProgressTime = T;
	}
	else if (T - ProgressTime > Settings->StuckSeconds)
	{
		// Not getting anywhere: hop, then back off to a nearby reachable spot (a fresh map-wide roam
		// point can lead straight back into the same obstacle).
		Self->Jump();
		StopMovement();
		bMoving = false;
		ProgressTime = T;
		if (UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
		{
			FNavLocation Escape;
			if (Nav->GetRandomReachablePointInRadius(Self->GetActorLocation(), 600.f, Escape)
				&& FVector::Dist2D(Escape.Location, Self->GetActorLocation()) > 200.f)
			{
				MoveToPoint(Escape.Location, false);
			}
		}
		if (Mode == EBotMode::Roam || Mode == EBotMode::Investigate)
		{
			NoiseTime = -1000.0;
		}
	}
}

bool AFPSBotController::MoveToPoint(const FVector& Goal, bool bWalk)
{
	AFPSCharacter* Self = Me();
	Self->BotSetWalking(bWalk);
	if (bMoving && FVector::DistSquared(Goal, MoveGoal) < FMath::Square(150.f) && GetMoveStatus() == EPathFollowingStatus::Moving)
	{
		return true; // already on the way
	}
	const EPathFollowingRequestResult::Type Result = MoveToLocation(Goal, 80.f, true, true, true, true);
	bMoving = Result == EPathFollowingRequestResult::RequestSuccessful;
	if (Result == EPathFollowingRequestResult::Failed)
	{
		UE_LOG(LogTemp, Warning, TEXT("[BOT] %s cannot path to %s (no nav mesh there?)"), (PlayerState ? *PlayerState->GetPlayerName() : TEXT("?")), *Goal.ToCompactString());
	}
	if (bMoving)
	{
		MoveGoal = Goal;
	}
	return Result != EPathFollowingRequestResult::Failed;
}

// ---------------------------------------------------------------- places

bool AFPSBotController::IsPointHiddenFrom(const FVector& ThreatEye, const FVector& Point) const
{
	// Hidden standing up (head height) from where the threat looks.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BotCover), false, GetPawn());
	Params.AddIgnoredActor(Enemy.Get());
	FHitResult Hit;
	return GetWorld()->LineTraceSingleByChannel(Hit, ThreatEye, Point + FVector(0.f, 0.f, 60.f), ECC_Visibility, Params)
		&& !Cast<APawn>(Hit.GetActor());
}

bool AFPSBotController::FindCover(const FVector& ThreatEye, FVector& OutPoint) const
{
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	const AFPSCharacter* Self = Me();
	if (!Nav || !Self)
	{
		return false;
	}
	const FVector Origin = Self->GetActorLocation();
	const float ThreatDist = FVector::Dist2D(Origin, ThreatEye);
	float BestScore = TNumericLimits<float>::Max();
	bool bFound = false;
	for (int32 i = 0; i < Settings->CoverSamples; ++i)
	{
		// Rings around the bot, more samples further out.
		const float Angle = (2.f * PI * i) / Settings->CoverSamples + FMath::FRandRange(-0.2f, 0.2f);
		const float Radius = Settings->CoverSearchRadius * FMath::Sqrt((i % 4 + 1) / 4.f);
		FNavLocation NavPoint;
		if (!Nav->ProjectPointToNavigation(Origin + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.f) * Radius, NavPoint, FVector(100.f, 100.f, 300.f)))
		{
			continue;
		}
		if (!IsPointHiddenFrom(ThreatEye, NavPoint.Location))
		{
			continue;
		}
		// Near is good; running towards the threat to get there is bad.
		float Score = FVector::Dist2D(Origin, NavPoint.Location);
		if (FVector::Dist2D(NavPoint.Location, ThreatEye) < ThreatDist * 0.8f)
		{
			Score += 2000.f;
		}
		if (Score < BestScore)
		{
			BestScore = Score;
			OutPoint = NavPoint.Location;
			bFound = true;
		}
	}
	return bFound;
}

bool AFPSBotController::FindRoamPoint(FVector& OutPoint) const
{
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Nav)
	{
		return false;
	}
	// Around the middle of the map's player starts, leaning towards the enemy team's spawn
	// (a start tagged A or B; on maps without team starts, towards its side along X).
	FVector Centre = FVector::ZeroVector;
	int32 NumStarts = 0;
	const AFPSPlayerState* PS = GetPlayerState<AFPSPlayerState>();
	const FName EnemyTag = PS && PS->Team == 0 ? FName(TEXT("B")) : FName(TEXT("A"));
	const APlayerStart* EnemyStart = nullptr;
	for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
	{
		Centre += It->GetActorLocation();
		++NumStarts;
		if (It->PlayerStartTag == EnemyTag)
		{
			EnemyStart = *It;
		}
	}
	Centre /= FMath::Max(NumStarts, 1);
	const float EnemySide = PS && PS->Team == 0 ? 1.f : -1.f;
	const FVector Lean = EnemyStart ? (EnemyStart->GetActorLocation() - Centre) * 0.3f : FVector(EnemySide * Settings->RoamRadius * 0.3f, 0.f, 0.f);
	FNavLocation Point;
	if (Nav->GetRandomReachablePointInRadius(Centre + Lean, Settings->RoamRadius, Point))
	{
		OutPoint = Point.Location;
		return true;
	}
	return false;
}
