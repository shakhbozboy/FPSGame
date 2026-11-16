#include "FPSWeapon.h"
#include "FPSLocalView.h"
#include "FPSCharacter.h"
#include "GameFramework/Character.h"
#include "FPSGrenade.h"
#include "FPSSound.h"
#include "FPSBloodFX.h"
#include "FPSTracerFX.h"
#include "FPSImpactFX.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#include "Engine/DamageEvents.h"
#include "DrawDebugHelpers.h"
#include "Engine/StaticMeshActor.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Engine/Engine.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/ConstructorHelpers.h"

AFPSWeapon::AFPSWeapon()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	WeaponMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("WeaponMesh"));
	WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WeaponMesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
	RootComponent = WeaponMesh;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));

	MuzzleFlashMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MuzzleFlashMesh"));
	MuzzleFlashMesh->SetupAttachment(WeaponMesh, MuzzleSocketName);
	MuzzleFlashMesh->SetStaticMesh(SphereMesh.Object);
	MuzzleFlashMesh->SetRelativeScale3D(FVector(0.22f, 0.09f, 0.09f));
	MuzzleFlashMesh->SetRelativeLocation(FVector(8.f, 0.f, 0.f));
	MuzzleFlashMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MuzzleFlashMesh->CastShadow = false;
	MuzzleFlashMesh->SetHiddenInGame(true);
	MuzzleFlashMesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);

	MuzzleFlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MuzzleFlashLight"));
	MuzzleFlashLight->SetupAttachment(WeaponMesh, MuzzleSocketName);
	MuzzleFlashLight->SetRelativeLocation(FVector(15.f, 0.f, 0.f));
	MuzzleFlashLight->SetIntensityUnits(ELightUnits::Candelas);
	MuzzleFlashLight->SetIntensity(0.f);
	MuzzleFlashLight->SetLightColor(FLinearColor(1.f, 0.62f, 0.25f));
	MuzzleFlashLight->SetAttenuationRadius(450.f);
	MuzzleFlashLight->SetCastShadows(false);

	DisplayMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DisplayMesh"));
	// Attached at the muzzle so the model's placement is in barrel space (X = along the barrel).
	DisplayMesh->SetupAttachment(WeaponMesh, MuzzleSocketName);
	DisplayMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DisplayMesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);

	TracerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("TracerMesh"));
	TracerMesh->SetupAttachment(WeaponMesh);
	TracerMesh->SetUsingAbsoluteLocation(true);
	TracerMesh->SetUsingAbsoluteRotation(true);
	TracerMesh->SetUsingAbsoluteScale(true);
	TracerMesh->SetStaticMesh(CylinderMesh.Object);
	TracerMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	TracerMesh->CastShadow = false;
	TracerMesh->SetHiddenInGame(true);

	// AK-style spray: straight climb for the first shots, then sways right, left, right.
	SprayPattern = {
		{0.0f, 0.0f}, {0.4f, 0.0f}, {1.0f, 0.05f}, {1.8f, 0.1f}, {2.7f, 0.1f},
		{3.6f, 0.05f}, {4.4f, -0.05f}, {5.1f, 0.1f}, {5.6f, 0.3f}, {5.9f, 0.7f},
		{6.1f, 1.2f}, {6.2f, 1.6f}, {6.2f, 1.9f}, {6.3f, 1.7f}, {6.4f, 1.1f},
		{6.4f, 0.4f}, {6.5f, -0.4f}, {6.6f, -1.2f}, {6.6f, -1.9f}, {6.7f, -2.4f},
		{6.8f, -2.6f}, {6.8f, -2.3f}, {6.9f, -1.7f}, {7.0f, -1.0f}, {7.0f, -0.3f},
		{7.1f, 0.4f}, {7.1f, 1.0f}, {7.2f, 1.4f}, {7.2f, 1.6f}, {7.3f, 1.5f}
	};
}

void AFPSWeapon::BeginPlay()
{
	Super::BeginPlay();

	if (bBoltAction || GetNumZoomLevels() > 0)
	{
		SetActorTickEnabled(true);
		bWeaponDebug = FParse::Param(FCommandLine::Get(), TEXT("SniperDebug"));
	}
	if (bMelee)
	{
		SetActorTickEnabled(true);
		ApplyKnifeSkin();
	}
	if (bThrowable)
	{
		SetActorTickEnabled(true);
		FParse::Value(FCommandLine::Get(), TEXT("GrenadeFreeze="), DebugFreezeState);
		bGrenadeDebug = FParse::Param(FCommandLine::Get(), TEXT("GrenadeDebug"));
	}

	if (TracerMaterial)
	{
		TracerMesh->SetMaterial(0, TracerMaterial);
	}
	if (MuzzleFlashMaterial)
	{
		MuzzleFlashMesh->SetMaterial(0, MuzzleFlashMaterial);
	}

	for (UStaticMesh* Part : DisplayParts)
	{
		if (!Part) continue;
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
		Comp->SetStaticMesh(Part);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
		Comp->SetupAttachment(DisplayMesh);
		Comp->SetOnlyOwnerSee(true);
		Comp->RegisterComponent();
	}
	if (DisplayMesh->GetStaticMesh() || DisplayParts.Num() > 0)
	{
		WeaponMesh->SetVisibility(false, false);
	}
	// The first-person gun is only drawn for its owner; other players see the copy in the body's hand.
	WeaponMesh->SetOnlyOwnerSee(true);
	DisplayMesh->SetOnlyOwnerSee(true);
	MuzzleFlashMesh->SetOnlyOwnerSee(true);

	CurrentAmmo = MaxAmmo;
	ReserveAmmo = MaxReserveAmmo;
	OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo);
}

void AFPSWeapon::AttachToHand(USceneComponent* HandMesh, FName HandSocket)
{
	AttachToComponent(HandMesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, HandSocket);

	if (WeaponMesh->DoesSocketExist(GripSocketName))
	{
		const FTransform GripInMesh = WeaponMesh->GetSocketTransform(GripSocketName, RTS_Component);
		SetActorRelativeTransform(GripInMesh.Inverse() * HandAdjustment);
	}
	else
	{
		SetActorRelativeTransform(HandAdjustment);
	}
}

bool AFPSWeapon::GetLeftHandGripWorld(FTransform& OutTransform) const
{
	if (bThrowable && GrenadeState == EGrenadeState::PinPull)
	{
		// Left hand reaches the top of the grenade, then tugs the pin away.
		const FVector Top = DisplayMesh->GetComponentTransform().TransformPosition(FVector(0.f, 0.f, 11.f));
		const float Tug = FMath::Clamp((GetGrenadeStateAlpha() - 0.6f) / 0.4f, 0.f, 1.f);
		const AActor* OwnerActor = GetOwner();
		const FVector Away = OwnerActor ? -OwnerActor->GetActorRightVector() : FVector::ZeroVector;
		OutTransform = FTransform(DisplayMesh->GetComponentQuat(), Top + Away * 12.f * Tug);
		return true;
	}
	if (!bHasLeftHandGrip)
	{
		return false;
	}
	OutTransform = LeftHandGrip * WeaponMesh->GetComponentTransform();
	return true;
}

void AFPSWeapon::StartFire()
{
	if (bIsReloading || IsHidden())
	{
		return;
	}

	if (bThrowable)
	{
		return; // Grenades are driven by SetGrenadeButton.
	}

	const float FirstDelay = GetFireCooldown();
	if (bBoltAction && FirstDelay > KINDA_SMALL_NUMBER)
	{
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] fire blocked, cooldown %.2f bolt=%d time=%.3f"), FirstDelay, bBoltCycling ? 1 : 0, GetWorld()->TimeSeconds);
	}
	if (bAutomatic)
	{
		GetWorldTimerManager().SetTimer(TimerHandle_ShotTimerExpired, this, &AFPSWeapon::Fire, TimeBetweenShots, true, FirstDelay);
	}
	else if (FirstDelay <= KINDA_SMALL_NUMBER)
	{
		// Semi-auto: one shot per click, clicks faster than the fire rate are ignored.
		Fire();
	}
}

void AFPSWeapon::StopFire()
{
	GetWorldTimerManager().ClearTimer(TimerHandle_ShotTimerExpired);
}

void AFPSWeapon::StartReload()
{
	if (bMelee || bThrowable || bIsReloading || CurrentAmmo == MaxAmmo || (UsesReserveAmmo() && ReserveAmmo <= 0))
	{
		return;
	}

	StopFire();
	bIsReloading = true;
	OnReloadStarted.Broadcast();

	if (ReloadSound)
	{
		FPSPlayOwnerSound2D(this, ReloadSound);
	}

	GetWorldTimerManager().SetTimer(TimerHandle_Reload, this, &AFPSWeapon::FinishReload, ReloadTime, false);
}

void AFPSWeapon::FinishReload()
{
	bIsReloading = false;
	if (UsesReserveAmmo())
	{
		const int32 Taken = FMath::Min(MaxAmmo - CurrentAmmo, ReserveAmmo);
		CurrentAmmo += Taken;
		ReserveAmmo -= Taken;
	}
	else
	{
		CurrentAmmo = MaxAmmo;
	}
	UE_LOG(LogTemp, Warning, TEXT("[SNIPER] reload done ammo %d reserve %d"), CurrentAmmo, ReserveAmmo);
	SprayProgress = 0.f;
	OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo);
}

float AFPSWeapon::GetDecayedSprayProgress() const
{
	const float SinceLastShot = GetWorld()->TimeSeconds - LastFireTime;
	// Holding the trigger fires every TimeBetweenShots, so only recover beyond that interval.
	const float RecoveryTime = FMath::Max(SinceLastShot - TimeBetweenShots, 0.f);
	return FMath::Max(SprayProgress - RecoveryTime * SprayRecoveryRate, 0.f);
}

FVector2D AFPSWeapon::GetPatternOffset(int32 ShotIndex) const
{
	if (SprayPattern.Num() == 0)
	{
		return FVector2D::ZeroVector;
	}
	return SprayPattern[FMath::Clamp(ShotIndex, 0, SprayPattern.Num() - 1)];
}

float AFPSWeapon::GetCurrentSpread() const
{
	const float Target = GetTargetSpread();
	const AFPSCharacter* OwnerCharacter = Cast<AFPSCharacter>(GetOwner());
	// The sniper keeps its own rule (perfect as soon as you stand still, scoped or not), so quick/no-scopes work.
	if (!OwnerCharacter || (bBoltAction && !OwnerCharacter->GetCharacterMovement()->IsFalling()))
	{
		return Target;
	}
	const double Now = GetWorld()->TimeSeconds;
	if (SmoothedSpread < 0.f)
	{
		SmoothedSpread = Target;
	}
	else
	{
		const float Dt = FMath::Clamp(float(Now - SmoothedSpreadTime), 0.f, 1.f);
		const float Tau = Target > SmoothedSpread ? SpreadRiseTime : SpreadRecoverTime;
		SmoothedSpread += (Target - SmoothedSpread) * (1.f - FMath::Exp(-Dt / FMath::Max(Tau, 0.001f)));
	}
	SmoothedSpreadTime = Now;
	return SmoothedSpread;
}

float AFPSWeapon::GetTargetSpread() const
{
	const AFPSCharacter* OwnerCharacter = Cast<AFPSCharacter>(GetOwner());
	if (!OwnerCharacter)
	{
		return StandingSpread;
	}

	const UCharacterMovementComponent* Movement = OwnerCharacter->GetCharacterMovement();
	const bool bScoped = GetNumZoomLevels() > 0 && OwnerCharacter->IsScoped();
	if (Movement->IsFalling())
	{
		return AirSpread;
	}
	// Sniper: scoped or not, a shot goes exactly where the scope would put it (CS2 AWP style no-scope).
	if (bBoltAction)
	{
		// Scoped: perfect when still, grows fast with speed, and settles shortly after stopping.
		const float Alpha = FMath::Clamp(OwnerCharacter->GetVelocity().Size2D() / FMath::Max(OwnerCharacter->GetRunSpeed(), 1.f), 0.f, 1.f);
		const float Settle = FMath::Clamp(1.f - (GetWorld()->TimeSeconds - LastMovingTime) / FMath::Max(ScopedSettleTime, 0.01f), 0.f, 1.f);
		return ScopedSpread + ScopedMovingSpread * FMath::Max(FMath::Sqrt(Alpha), Settle * 0.5f);
	}

	const float RunSpeed = FMath::Max(OwnerCharacter->GetRunSpeed(), 1.f);
	const float SpeedAlpha = FMath::Clamp(OwnerCharacter->GetVelocity().Size2D() / RunSpeed, 0.f, 1.f);
	const float MoveScale = (OwnerCharacter->IsWalking() ? WalkingSpreadScale : 1.f) * (Movement->IsCrouching() ? CrouchMoveScale : 1.f);
	const float BaseSpread = bScoped ? ScopedSpread : (Movement->IsCrouching() ? CrouchSpread : StandingSpread);

	const float SprayExtra = FMath::Min(GetDecayedSprayProgress() * SpreadPerSprayShot, MaxSprayExtraSpread);
	return FMath::Min(BaseSpread + SpeedAlpha * SpeedAlpha * MaxMovingSpread * MoveScale + SprayExtra, MaxSpread);
}

void AFPSWeapon::Fire()
{
	if (bMelee)
	{
		return; // Knife attacks are driven by SetKnifeButton.
	}
	if (CurrentAmmo <= 0)
	{
		StopFire();
		if (UsesReserveAmmo() && ReserveAmmo <= 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("[SNIPER] empty click"));
			if (EmptySound)
			{
				FPSPlayOwnerSound2D(this, EmptySound);
			}
			return;
		}
		StartReload();
		return;
	}

	AFPSCharacter* OwnerCharacter = Cast<AFPSCharacter>(GetOwner());
	AController* OwnerController = OwnerCharacter ? OwnerCharacter->GetController() : nullptr;
	if (!OwnerController)
	{
		return;
	}

	const float Spread = GetCurrentSpread();
	SprayProgress = GetDecayedSprayProgress();
	const int32 ShotIndex = FMath::FloorToInt(SprayProgress);
	const FVector2D PatternOffset = GetPatternOffset(ShotIndex);
	const FVector2D PreviousOffset = ShotIndex > 0 ? GetPatternOffset(ShotIndex - 1) : FVector2D::ZeroVector;

	FVector EyeLocation;
	FRotator ViewRotation;
	OwnerController->GetPlayerViewPoint(EyeLocation, ViewRotation);

	FRotator AimRotation = OwnerController->GetControlRotation() + OwnerCharacter->GetScopeSway();
	AimRotation.Pitch += PatternOffset.X;
	AimRotation.Yaw += PatternOffset.Y;
	const float ConeRadians = FMath::DegreesToRadians(FMath::Max(Spread, PelletSpread));
	if (bWeaponDebug)
	{
		DrawDebugCone(GetWorld(), EyeLocation, AimRotation.Vector(), 3000.f, FMath::Max(ConeRadians, 0.001f), FMath::Max(ConeRadians, 0.001f), 24, FColor::Green, false, 2.f);
	}
	if (bBoltAction)
	{
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] fire time=%.3f zoom=%d spread=%.2f speed=%.0f air=%d ammo=%d"), GetWorld()->TimeSeconds,
			OwnerCharacter->GetZoomLevel(), Spread, OwnerCharacter->GetVelocity().Size2D(), OwnerCharacter->GetCharacterMovement()->IsFalling() ? 1 : 0, CurrentAmmo - 1);
	}
	// The host applies damage directly; a client shows its own effects and asks the server to apply the hits.
	const bool bServer = OwnerCharacter->HasAuthority();
	// Only a human draws their own tracer here; everyone else (incl. the host for bots) gets it from MulticastShotFX.
	const bool bLocalTracer = FPSIsLocalHuman(OwnerCharacter);
	TArray<FVector> Directions;
	TArray<FVector> Impacts;
	for (int32 Pellet = 0; Pellet < PelletsPerShot; ++Pellet)
	{
		// CS-style inaccuracy: uniform random angle around the aim, random radius (not area-uniform),
		// so most bullets land near the centre and only a few reach the edge of the cone.
		FVector ShotDirection = AimRotation.Vector();
		if (ConeRadians > 0.f)
		{
			const float Radius = ConeRadians * FMath::FRand();
			const float Around = FMath::FRandRange(0.f, 2.f * PI);
			const FRotationMatrix AimMatrix(AimRotation);
			const FVector Offset = AimMatrix.GetUnitAxis(EAxis::Y) * FMath::Cos(Around) + AimMatrix.GetUnitAxis(EAxis::Z) * FMath::Sin(Around);
			ShotDirection = (ShotDirection * FMath::Cos(Radius) + Offset * FMath::Sin(Radius)).GetSafeNormal();
		}
		Directions.Add(ShotDirection);
		Impacts.Add(FireTrace(EyeLocation, ShotDirection, OwnerController, bLocalTracer && Pellet == 0, bServer));
	}
	const int32 Slot = OwnerCharacter->GetWeaponSlot(this);
	if (bServer)
	{
		OwnerCharacter->MulticastShotFX(Slot, Impacts);
	}
	else
	{
		OwnerCharacter->ServerFireShots(Slot, EyeLocation, Directions);
	}

	MuzzleFlashMesh->SetRelativeRotation(FRotator(0.f, 0.f, FMath::FRandRange(0.f, 360.f)));
	MuzzleFlashMesh->SetHiddenInGame(false);
	MuzzleFlashLight->SetIntensity(FMath::FRandRange(250.f, 400.f));
	GetWorldTimerManager().SetTimer(TimerHandle_HideFX, this, &AFPSWeapon::HideShotFX, TracerTime, false);

	if (FireSound)
	{
		FPSPlayOwnerSound2D(this, FireSound, 1.f, FireSoundPitch * FMath::FRandRange(0.95f, 1.05f));
	}
	if (FireEchoSound)
	{
		FPSPlayOwnerSound2D(this, FireEchoSound);
	}

	const FVector2D Kick = (PatternOffset - PreviousOffset) * ViewPunchScale;
	OwnerCharacter->AddViewPunch(FRotator(Kick.X + ShotKickPitch, Kick.Y + FMath::FRandRange(-0.1f, 0.1f), 0.f));

	SprayProgress += 1.f;
	LastFireTime = GetWorld()->TimeSeconds;
	CurrentAmmo--;
	OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo);
	OnFired.Broadcast();

	if (bBoltAction)
	{
		if (bUnscopeAfterShot)
		{
			OwnerCharacter->ForceUnscope();
		}
		if (CurrentAmmo > 0)
		{
			bBoltCycling = true;
			BoltEventIndex = 0;
		}
	}

	if (CurrentAmmo <= 0 && (!UsesReserveAmmo() || ReserveAmmo > 0))
	{
		StopFire();
		StartReload();
	}
}

FVector AFPSWeapon::FireTrace(const FVector& EyeLocation, const FVector& ShotDirection, AController* InstigatorController, bool bShowTracer, bool bApplyDamage)
{
	const FVector TraceEnd = EyeLocation + ShotDirection * FireRange;

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WeaponFire), true);
	QueryParams.AddIgnoredActor(GetOwner());
	QueryParams.AddIgnoredActor(this);
	QueryParams.bReturnPhysicalMaterial = true;

	FVector TraceStart = EyeLocation;
	FVector ImpactPoint = TraceEnd;
	float ShotDamage = Damage;
	for (int32 Layer = 0; Layer <= MaxPenetrations; ++Layer)
	{
		FHitResult Hit;
		if (!GetWorld()->LineTraceSingleByChannel(Hit, TraceStart, TraceEnd, ECC_Visibility, QueryParams))
		{
			ImpactPoint = TraceEnd;
			break;
		}
		ImpactPoint = Hit.ImpactPoint;
		const bool bHitTarget = ApplyBulletHit(Hit, ShotDirection, ShotDamage, InstigatorController, bApplyDamage);
		if (Cast<AFPSCharacter>(Hit.GetActor()))
		{
			const APawn* Shooter = Cast<APawn>(GetOwner());
			if (FPSIsLocalHuman(Shooter))
			{
				AFPSBloodFX::SpawnBloodHit(GetWorld(), Hit, ShotDirection);
			}
		}
		if (bWeaponDebug)
		{
			DrawDebugLine(GetWorld(), TraceStart, Hit.ImpactPoint, Layer == 0 ? FColor::Red : FColor::Orange, false, 2.f, 0, 0.6f);
		}

		// Wallbang: find where the bullet leaves this surface; thin enough surfaces let it through, weaker.
		UPrimitiveComponent* HitComponent = Hit.GetComponent();
		if (bHitTarget || PenetrationPower <= 0.f || Layer == MaxPenetrations || !HitComponent)
		{
			break;
		}
		FHitResult Exit;
		FCollisionQueryParams ExitParams(SCENE_QUERY_STAT(WeaponPenetration), true);
		const FVector Far = Hit.ImpactPoint + ShotDirection * PenetrationPower;
		if (!HitComponent->LineTraceComponent(Exit, Far, Hit.ImpactPoint + ShotDirection * 0.5f, ExitParams) || Exit.bStartPenetrating)
		{
			UE_LOG(LogTemp, Warning, TEXT("[SNIPER] stopped by %s (thicker than %.0f cm)"), *GetNameSafe(Hit.GetActor()), PenetrationPower);
			break;
		}
		const float Thickness = FVector::Dist(Hit.ImpactPoint, Exit.ImpactPoint);
		float MaterialScale = 1.f;
		if (Hit.PhysMaterial.IsValid())
		{
			if (const float* Found = PenetrationMaterialScale.Find(Hit.PhysMaterial->SurfaceType))
			{
				MaterialScale = *Found;
			}
		}
		ShotDamage *= PenetrationDamageScale * MaterialScale * (1.f - 0.5f * Thickness / PenetrationPower);
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] penetrated %s thickness %.1f cm, damage now %.1f"), *GetNameSafe(Hit.GetActor()), Thickness, ShotDamage);
		SpawnBulletDecal(Exit, Exit.ImpactNormal);
		TraceStart = Exit.ImpactPoint + ShotDirection * 1.f;
	}

	if (!bShowTracer)
	{
		return ImpactPoint;
	}

	// The flash mesh sits at the visible barrel tip (it follows per-weapon display offsets), so tracers start there too.
	const FVector MuzzleLocation = MuzzleFlashMesh->GetComponentLocation();
	const FVector TracerVector = ImpactPoint - MuzzleLocation;
	const float TracerLength = TracerVector.Size();
	if (TracerLength > 50.f)
	{
		// A 20 m streak flies from the muzzle to the hit.
		AFPSTracerFX::SpawnTracer(GetWorld(), MuzzleLocation, ImpactPoint, TracerMesh->GetStaticMesh(), TracerMaterial);
	}
	return ImpactPoint;
}

void AFPSWeapon::SetEquipped(bool bEquipped)
{
	if (!bEquipped && bThrowable && !IsHidden())
	{
		CancelGrenadeOnSwitch();
	}
	StopFire();
	if (!bEquipped)
	{
		// Switching away cancels a reload in progress, like CS.
		GetWorldTimerManager().ClearTimer(TimerHandle_Reload);
		bIsReloading = false;
		HideShotFX();
	}
	if (bBoltAction)
	{
		if (!bEquipped && bBoltCycling)
		{
			UE_LOG(LogTemp, Warning, TEXT("[SNIPER] quick-switch cancelled bolt time=%.3f"), GetWorld()->TimeSeconds);
		}
		// Quick-switch: leaving cancels the bolt; coming back waits only the deploy time.
		bBoltCycling = false;
		if (bEquipped)
		{
			LastFireTime = -100.f;
			NextFireTime = GetWorld()->TimeSeconds + DeployTime;
		}
	}
	SetActorHiddenInGame(!bEquipped);
	OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo);
	if (bEquipped && bThrowable)
	{
		OnGrenadeEquipped();
	}
	if (bMelee)
	{
		if (bEquipped) { OnKnifeEquipped(); }
		else { CancelKnife(); }
	}
}

void AFPSWeapon::HideShotFX()
{
	MuzzleFlashMesh->SetHiddenInGame(true);
	MuzzleFlashLight->SetIntensity(0.f);
	TracerMesh->SetHiddenInGame(true);
}

void AFPSWeapon::SetModelHidden(bool bHideModel)
{
	DisplayMesh->SetVisibility(!bHideModel, true);
}

void AFPSWeapon::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bBoltAction || GetNumZoomLevels() > 0)
	{
		TickBolt();
	}
	if (IsHidden())
	{
		return;
	}
	if (bMelee)
	{
		TickKnife(DeltaSeconds);
	}
	if (bThrowable)
	{
		TickGrenade(DeltaSeconds);
	}
}

TArray<FVector> AFPSWeapon::ServerFire(const FVector& EyeLocation, const TArray<FVector>& Directions, AController* InstigatorController)
{
	TArray<FVector> Impacts;
	for (const FVector& Direction : Directions)
	{
		Impacts.Add(FireTrace(EyeLocation, Direction.GetSafeNormal(), InstigatorController, false, true));
	}
	return Impacts;
}

void AFPSWeapon::PlayRemoteShotFX(const FVector& FromLocation, const FVector& MuzzleLocation, const TArray<FVector>& Impacts, bool bBulletHoles)
{
	if (FireSound)
	{
		// Other players' shots: loud nearby, fading out over about 60 m.
		UGameplayStatics::PlaySoundAtLocation(this, FireSound, FromLocation, FRotator::ZeroRotator, 1.f, FireSoundPitch, 0.f, FPSGetAttenuation(600.f, 6000.f));
	}
	for (const FVector& Impact : Impacts)
	{
		// Streak from the gun in the shooter's hands to the hit.
		AFPSTracerFX::SpawnTracer(GetWorld(), MuzzleLocation, Impact, TracerMesh->GetStaticMesh(), TracerMaterial);

		// Find the surface again locally so the bullet hole lands on it.
		const FVector Direction = (Impact - FromLocation).GetSafeNormal();
		FCollisionQueryParams Params(SCENE_QUERY_STAT(RemoteShot), false, GetOwner());
		Params.bReturnPhysicalMaterial = true;
		FHitResult Hit;
		if (!GetWorld()->LineTraceSingleByChannel(Hit, Impact - Direction * 20.f, Impact + Direction * 20.f, ECC_Visibility, Params))
		{
			continue;
		}
		if (Cast<AFPSCharacter>(Hit.GetActor()))
		{
			AFPSBloodFX::SpawnBloodHit(GetWorld(), Hit, Direction);
		}
		else if (bBulletHoles && !(Hit.GetActor() && (Cast<APawn>(Hit.GetActor()) || Hit.GetActor()->ActorHasTag(TEXT("Target")))))
		{
			SpawnBulletDecal(Hit, Hit.ImpactNormal);
		}
	}
}

void AFPSWeapon::SpawnBulletDecal(const FHitResult& Hit, const FVector& Normal)
{
	// Every bullet hole also gets its surface sound (and sparks on metal).
	AFPSImpactFX::Play(GetWorld(), Hit, TracerMesh->GetStaticMesh(), TracerMaterial);
	if (!BulletHoleDecal || !Hit.GetComponent())
	{
		return;
	}
	FRotator DecalRotation = (-Normal).Rotation();
	DecalRotation.Roll = FMath::FRandRange(0.f, 360.f);
	if (UDecalComponent* Decal = UGameplayStatics::SpawnDecalAttached(BulletHoleDecal, FVector(4.f, 2.6f, 2.6f),
		Hit.GetComponent(), NAME_None, Hit.ImpactPoint, DecalRotation, EAttachLocation::KeepWorldPosition, 20.f))
	{
		Decal->SetFadeScreenSize(0.0005f);
	}
}

bool AFPSWeapon::ApplyBulletHit(const FHitResult& Hit, const FVector& ShotDirection, float BaseDamage, AController* InstigatorController, bool bApplyDamage)
{
	AActor* HitActor = Hit.GetActor();
	UPrimitiveComponent* HitComponent = Hit.GetComponent();
	const FString Bone = Hit.BoneName.ToString().ToLower();
	const bool bHead = (HitComponent && HitComponent->ComponentHasTag(TEXT("Head"))) || Bone.Contains(TEXT("head")) || Bone.Contains(TEXT("neck"));
	const bool bLegs = (HitComponent && HitComponent->ComponentHasTag(TEXT("Legs"))) || Bone.Contains(TEXT("thigh")) || Bone.Contains(TEXT("calf")) || Bone.Contains(TEXT("foot"));
	bool bHeadHit = bHead;
	bool bLegsHit = bLegs;
	bool bStomachHit = !bHead && !bLegs && (Bone.Contains(TEXT("pelvis")) || Bone.Contains(TEXT("spine_01")));
	if (const ACharacter* HitCharacter = Cast<ACharacter>(HitActor); HitCharacter && HitComponent == HitCharacter->GetRootComponent())
	{
		// Player capsule: decide the body part from hit height.
		const float HalfHeight = HitCharacter->GetSimpleCollisionHalfHeight();
		const float Relative = Hit.ImpactPoint.Z - HitCharacter->GetActorLocation().Z;
		bHeadHit = Relative > HalfHeight - 25.f;
		bLegsHit = Relative < -HalfHeight * 0.15f;
		bStomachHit = !bHeadHit && !bLegsHit && Relative < HalfHeight * 0.15f;
	}
	const float FinalDamage = BaseDamage * (bHeadHit ? HeadMultiplier : bLegsHit ? LegMultiplier : bStomachHit ? StomachMultiplier : 1.f);
	const bool bTarget = HitActor && (Cast<APawn>(HitActor) || HitActor->ActorHasTag(TEXT("Target")));

	if (HitActor && bApplyDamage)
	{
		FPointDamageEvent DamageEvent(FinalDamage, Hit, ShotDirection, nullptr);
		HitActor->TakeDamage(FinalDamage, DamageEvent, InstigatorController, this);
	}
	if (bTarget && bApplyDamage)
	{
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] hit %s part=%s damage=%.1f"), *GetNameSafe(HitActor), bHeadHit ? TEXT("head") : bLegsHit ? TEXT("legs") : bStomachHit ? TEXT("stomach") : TEXT("chest"), FinalDamage);
		if (AFPSCharacter* OwnerCharacter = Cast<AFPSCharacter>(GetOwner()))
		{
			OwnerCharacter->NotifyHitMarker(bHeadHit);
		}
		if (bHeadHit && HeadshotSound && Cast<APawn>(GetOwner()) && Cast<APawn>(GetOwner())->IsLocallyControlled())
		{
			FPSPlayOwnerSound2D(this, HeadshotSound);
		}
	}
	if (HitComponent && HitComponent->IsSimulatingPhysics())
	{
		HitComponent->AddImpulseAtLocation(ShotDirection * 15000.f, Hit.ImpactPoint);
	}
	if (!bTarget)
	{
		SpawnBulletDecal(Hit, Hit.ImpactNormal);
	}
	return bTarget;
}

float AFPSWeapon::GetFireCooldown() const
{
	const float Now = GetWorld()->TimeSeconds;
	return FMath::Max3(LastFireTime + TimeBetweenShots - Now, NextFireTime - Now, 0.f);
}

float AFPSWeapon::GetBoltAlpha() const
{
	return bBoltCycling ? FMath::Clamp((GetWorld()->TimeSeconds - LastFireTime) / FMath::Max(TimeBetweenShots, 0.01f), 0.f, 1.f) : 0.f;
}

void AFPSWeapon::PlayScopeSound(bool bZoomIn)
{
	if (USoundBase* Sound = bZoomIn ? ScopeInSound.Get() : ScopeOutSound.Get())
	{
		FPSPlayOwnerSound2D(this, Sound);
	}
}

void AFPSWeapon::TickBolt()
{
	if (const AFPSCharacter* OwnerCharacter = Cast<AFPSCharacter>(GetOwner()))
	{
		if (OwnerCharacter->GetVelocity().Size2D() > 20.f)
		{
			LastMovingTime = GetWorld()->TimeSeconds;
		}
		if (bWeaponDebug && GEngine && !IsHidden())
		{
			GEngine->AddOnScreenDebugMessage(9102, 0.f, FColor::Green, FString::Printf(TEXT("Sniper %s  zoom=%d  spread=%.2f  cooldown=%.2f  ammo=%d/%d"),
				bIsReloading ? TEXT("Reload") : bBoltCycling ? TEXT("BoltCycle") : OwnerCharacter->IsScoped() ? TEXT("Scoped") : TEXT("Idle"),
				OwnerCharacter->GetZoomLevel(), GetCurrentSpread(), GetFireCooldown(), CurrentAmmo, ReserveAmmo));
		}
	}
	if (!bBoltCycling)
	{
		return;
	}

	// Bolt events: lift, pull back (casing ejects), push forward, lock.
	static const float EventTimes[] = { 0.15f, 0.4f, 0.65f, 0.85f };
	static const TCHAR* EventNames[] = { TEXT("bolt up"), TEXT("bolt back"), TEXT("bolt forward"), TEXT("bolt lock") };
	const float Alpha = GetBoltAlpha();
	while (BoltEventIndex < 4 && Alpha >= (BoltEventIndex == 1 ? ShellEjectFraction : EventTimes[BoltEventIndex]))
	{
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] %s time=%.3f"), EventNames[BoltEventIndex], GetWorld()->TimeSeconds);
		USoundBase* Sound = BoltEventIndex == 0 ? BoltUpSound.Get() : BoltEventIndex == 1 ? BoltBackSound.Get() : BoltEventIndex == 2 ? BoltForwardSound.Get() : nullptr;
		if (Sound)
		{
			FPSPlayOwnerSound2D(this, Sound);
		}
		if (BoltEventIndex == 1)
		{
			EjectShell();
		}
		++BoltEventIndex;
	}
	if (Alpha >= 1.f)
	{
		bBoltCycling = false;
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] bolt cycle done time=%.3f"), GetWorld()->TimeSeconds);
	}
}

void AFPSWeapon::EjectShell()
{
	static UStaticMesh* CylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (!CylinderMesh || IsHidden())
	{
		return;
	}
	const FTransform Port = DisplayMesh->GetComponentTransform();
	const FVector Right = GetOwner() ? GetOwner()->GetActorRightVector() : FVector::RightVector;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (AStaticMeshActor* Shell = GetWorld()->SpawnActor<AStaticMeshActor>(Port.GetLocation() + FVector(0.f, 0.f, 6.f), FRotator(0.f, 0.f, 90.f), Params))
	{
		UStaticMeshComponent* Mesh = Shell->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(CylinderMesh);
		Mesh->SetWorldScale3D(FVector(0.012f, 0.012f, 0.06f));
		Mesh->SetCollisionProfileName(TEXT("PhysicsActor"));
		Mesh->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		Mesh->SetSimulatePhysics(true);
		Mesh->SetPhysicsLinearVelocity(Right * 220.f + FVector(0.f, 0.f, 160.f) + (GetOwner() ? GetOwner()->GetVelocity() : FVector::ZeroVector));
		Mesh->SetPhysicsAngularVelocityInDegrees(FVector(FMath::FRandRange(-720.f, 720.f), 900.f, 0.f));
		Shell->SetLifeSpan(3.f);
	}
}
