#include "FPSCharacter.h"
#include "FPSLocalView.h"
#include "FPSWeapon.h"
#include "FPSGameMode.h"
#include "FPSPlayerState.h"
#include "Engine/SkeletalMesh.h"
#include "FPSHUD.h"
#include "FPSImpactFX.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Algo/Find.h"
#include "FPSBackendSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Components/StaticMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/DamageEvents.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "FPSTargetDummy.h"
#include "EngineUtils.h"
#include "Engine/StaticMeshActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/AnimSequence.h"
#include "Misc/Paths.h"
#include "FPSBodyAnimInstance.h"
#include "FPSGrenadeNotifies.h"
#include "FPSPauseMenu.h"
#include "Animation/AnimMontage.h"
#include "FPSSound.h"
#include "Sound/SoundBase.h"
#include "Components/PoseableMeshComponent.h"
#include "TwoBoneIK.h"
#include "TimerManager.h"
#include "Engine/Engine.h"

AFPSCharacter::AFPSCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);

	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = true;
	bUseControllerRotationRoll = false;

	UCharacterMovementComponent* Movement = GetCharacterMovement();
	Movement->bOrientRotationToMovement = false;
	Movement->RotationRate = FRotator(0.f, 720.f, 0.f);
	Movement->JumpZVelocity = 420.f;
	Movement->AirControl = 0.3f;
	Movement->MaxWalkSpeed = RunSpeed;
	Movement->MaxWalkSpeedCrouched = CrouchSpeed;
	Movement->MaxAcceleration = 2600.f;
	Movement->BrakingDecelerationWalking = 2600.f;
	Movement->GroundFriction = 8.f;
	Movement->GetNavAgentPropertiesRef().bCanCrouch = true;

	FirstPersonCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FirstPersonCamera"));
	FirstPersonCamera->SetupAttachment(GetCapsuleComponent());
	FirstPersonCamera->SetRelativeLocation(FVector(-10.f, 0.f, 60.f));
	FirstPersonCamera->bUsePawnControlRotation = false;
	FirstPersonCamera->SetFieldOfView(90.f);

	FirstPersonMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("FirstPersonMesh"));
	FirstPersonMesh->SetupAttachment(FirstPersonCamera);
	FirstPersonMesh->SetOnlyOwnerSee(true);
	FirstPersonMesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
	FirstPersonMesh->bCastDynamicShadow = false;
	FirstPersonMesh->CastShadow = false;
	FirstPersonMesh->SetRelativeLocation(FVector(-0.5f, -4.4f, -155.7f));
	// Drives the pose and holds the weapon but isn't drawn; ViewmodelArms renders the IK-corrected copy.
	FirstPersonMesh->SetVisibility(false);
	FirstPersonMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

	ViewmodelArms = CreateDefaultSubobject<UPoseableMeshComponent>(TEXT("ViewmodelArms"));
	ViewmodelArms->SetupAttachment(FirstPersonMesh);
	ViewmodelArms->SetOnlyOwnerSee(true);
	ViewmodelArms->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
	ViewmodelArms->CastShadow = false;
	ViewmodelArms->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	// Full body is visible to the owner too (legs/torso when looking down); head and arms are hidden for the owner
	// in BeginPlay so the camera doesn't clip the head and the viewmodel arms aren't doubled.
	ThirdPersonCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("ThirdPersonCamera"));
	ThirdPersonCamera->SetupAttachment(FirstPersonCamera);
	// Off to the right and slightly ahead, looking back at the arms and gun.
	ThirdPersonCamera->SetRelativeLocationAndRotation(FVector(85.f, 120.f, 5.f), FRotator(-10.f, -115.f, 0.f));
	ThirdPersonCamera->SetFieldOfView(80.f);
	ThirdPersonCamera->SetAutoActivate(false);

	GetMesh()->SetOwnerNoSee(false);
	GetMesh()->bCastHiddenShadow = true;

	// Bullets trace on the Visibility channel; the default Pawn profile ignores it, so players could not be shot.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	ThirdPersonWeapon = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ThirdPersonWeapon"));
	ThirdPersonWeapon->SetupAttachment(GetMesh(), TEXT("hand_r"));
	ThirdPersonWeapon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ThirdPersonWeapon->SetOwnerNoSee(true);
}

void AFPSCharacter::BeginPlay()
{
	Super::BeginPlay();
	// The team arrives with the player state (later on clients): check until it is known, then dress the body.
	GetWorldTimerManager().SetTimer(TimerHandle_TeamLook, this, &AFPSCharacter::TryApplyTeamLook, 0.2f, true, 0.f);

	if (FParse::Param(FCommandLine::Get(), TEXT("GrenadeTest")))
	{
		// Scripted presses: overhand, lob, medium, tap, cancel, running throw, jump throw.
		auto At = [this](float Time, TFunction<void()> Action)
		{
			FTimerHandle Handle;
			GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [Action]() { Action(); }), Time, false);
		};
		auto Button = [this](bool bPrimary, bool bDown)
		{
			UE_LOG(LogTemp, Warning, TEXT("[GRENADE] test button %s %s time=%.3f"), bPrimary ? TEXT("LMB") : TEXT("RMB"), bDown ? TEXT("down") : TEXT("up"), GetWorld()->TimeSeconds);
			if (CurrentWeapon && CurrentWeapon->IsThrowable()) { CurrentWeapon->SetGrenadeButton(bPrimary, bDown); }
		};
		At(5.f, [Button]() { Button(true, true); });    At(6.f, [Button]() { Button(true, false); });
		At(10.f, [Button]() { Button(false, true); });  At(11.f, [Button]() { Button(false, false); });
		At(15.f, [Button]() { Button(true, true); Button(false, true); });
		At(16.f, [Button]() { Button(true, false); Button(false, false); });
		At(20.f, [Button]() { Button(true, true); });   At(20.02f, [Button]() { Button(true, false); });
		At(25.f, [Button]() { Button(true, true); });
		At(26.f, [this]() { UE_LOG(LogTemp, Warning, TEXT("[GRENADE] test cancel")); EquipSlot(0); });
		At(27.f, [this]() { EquipSlot(6); });
		At(30.f, [Button]() { Button(true, true); });
		At(31.f, [this, Button]() { LaunchCharacter(GetActorForwardVector() * 600.f, true, false); Button(true, false); });
		At(36.f, [Button]() { Button(true, true); });
		At(37.f, [this, Button]() { LaunchCharacter(FVector(0.f, 0.f, 420.f), false, true); Button(true, false); });
		At(42.f, [this]() { UE_LOG(LogTemp, Warning, TEXT("[GRENADE] test done")); if (FParse::Param(FCommandLine::Get(), TEXT("TestExit"))) { FGenericPlatformMisc::RequestExit(false); } });
		// Count is finite now: give the test enough grenades, from the start.
		At(1.f, [this]() { EquipSlot(6); for (AFPSWeapon* W : Weapons) { if (W && W->IsThrowable()) { W->DebugSetGrenadeCount(20); } } });
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("KnifeTest")))
	{
		// Knife: dummy in front, then slash x3 (alternating), stab, inspect cancelled by a slash, holster mid-stab, quit.
		auto At = [this](float Time, TFunction<void()> Action)
		{
			FTimerHandle Handle;
			GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [Action]() { Action(); }), Time, false);
		};
		auto Knife = [this](bool bPrimary)
		{
			UE_LOG(LogTemp, Warning, TEXT("[KNIFE] test %s t=%.3f state=%s"), bPrimary ? TEXT("LMB") : TEXT("RMB"), GetWorld()->TimeSeconds,
				CurrentWeapon ? *UEnum::GetValueAsString(CurrentWeapon->GetKnifeState()) : TEXT("-"));
			if (CurrentWeapon && CurrentWeapon->IsMelee()) { CurrentWeapon->SetKnifeButton(bPrimary, true); CurrentWeapon->SetKnifeButton(bPrimary, false); }
		};
		At(2.f, [this]() { SpawnDummy(0); });
		// Stand 50 cm in front of the dummy, facing it (bBehind: 50 cm behind it, facing the same way).
		auto PlaceAtDummy = [this](bool bBehind)
		{
			for (TActorIterator<AFPSTargetDummy> It(GetWorld()); It; ++It)
			{
				const FVector Fwd = It->GetActorForwardVector().GetSafeNormal2D();
				const FVector At = It->GetActorLocation() + (bBehind ? -Fwd : Fwd) * 50.f;
				SetActorLocation(FVector(At.X, At.Y, GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
				const FRotator Face = (bBehind ? Fwd : -Fwd).Rotation();
				if (Controller) { Controller->SetControlRotation(FRotator(-5.f, Face.Yaw, 0.f)); }
				SetActorRotation(FRotator(0.f, Face.Yaw, 0.f));
				UE_LOG(LogTemp, Warning, TEXT("[KNIFE] test placed %s dummy %s"), bBehind ? TEXT("behind") : TEXT("in front of"), *It->GetName());
				return;
			}
		};
		At(2.5f, [PlaceAtDummy]() { PlaceAtDummy(false); });
		At(3.f, [this]() { EquipSlot(4); });
		At(3.8f, [this]() { UE_LOG(LogTemp, Warning, TEXT("[KNIFE] test speed=%.0f (guns %.0f)"), GetCharacterMovement()->MaxWalkSpeed, RunSpeed); });
		At(4.f, [Knife]() { Knife(true); });
		At(4.1f, [Knife]() { Knife(true); }); // inside cooldown: must be ignored
		At(4.6f, [Knife]() { Knife(true); });
		At(5.2f, [Knife]() { Knife(true); });
		At(6.f, [Knife]() { Knife(false); });
		At(7.3f, [PlaceAtDummy]() { PlaceAtDummy(true); });
		At(7.5f, [Knife]() { Knife(false); }); // backstab
		At(9.f, [this]() { Inspect(); UE_LOG(LogTemp, Warning, TEXT("[KNIFE] test inspect state=%s"), *UEnum::GetValueAsString(CurrentWeapon->GetKnifeState())); });
		At(9.5f, [Knife]() { Knife(true); }); // cancels the inspect
		At(10.f, [Knife]() { Knife(false); });
		At(10.15f, [this]() { UE_LOG(LogTemp, Warning, TEXT("[KNIFE] test switch mid-stab")); EquipSlot(0); });
		At(12.f, [this]() { UE_LOG(LogTemp, Warning, TEXT("[KNIFE] test done")); FGenericPlatformMisc::RequestExit(false); });
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("SniperTest")))
	{
		auto At = [this](float Time, TFunction<void()> Action)
		{
			FTimerHandle Handle;
			GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [Action]() { Action(); }), Time, false);
		};
		auto Fire = [this](const TCHAR* Label)
		{
			UE_LOG(LogTemp, Warning, TEXT("[SNIPER] test: %s time=%.3f"), Label, GetWorld()->TimeSeconds);
			if (CurrentWeapon) { CurrentWeapon->StartFire(); CurrentWeapon->StopFire(); }
		};
		auto DummyPart = [this](float Height) -> FVector
		{
			for (TActorIterator<AFPSTargetDummy> It(GetWorld()); It; ++It) { return It->GetActorLocation() + FVector(0.f, 0.f, Height); }
			return FVector::ZeroVector;
		};
		At(3.f, [this]() { EquipSlot(5); SpawnDummy(0); });
		At(4.f, [this, DummyPart]() { AimAt(DummyPart(117.f)); });
		At(5.f, [this]() { ToggleScope(); });
		At(5.5f, [Fire]() { Fire(TEXT("scoped still body")); });
		At(5.8f, [this]() { ToggleScope(); });
		At(7.3f, [this]() { ToggleScope(); });
		At(7.5f, [this]() { ToggleScope(); });
		At(7.7f, [this, DummyPart]() { AimAt(DummyPart(42.f)); });
		At(8.f, [Fire]() { Fire(TEXT("zoom2 legs")); });
		At(9.8f, [this, DummyPart]() { AimAt(DummyPart(117.f)); });
		At(10.f, [Fire]() { Fire(TEXT("unscoped body")); });
		At(10.2f, [this]() { EquipLastWeapon(); });
		At(10.5f, [this]() { EquipLastWeapon(); });
		At(10.7f, [Fire]() { Fire(TEXT("quick-switch too early")); });
		At(11.1f, [Fire]() { Fire(TEXT("quick-switch after deploy")); });
		At(12.8f, [this, DummyPart]() { AimAt(DummyPart(163.f)); ToggleScope(); });
		At(13.1f, [Fire]() { Fire(TEXT("headshot (last round)")); });
		At(18.f, [this]() { for (TActorIterator<AFPSTargetDummy> It(GetWorld()); It; ++It) { It->Destroy(); } SpawnDummy(1); });
		At(18.5f, [this, DummyPart]() { AimAt(DummyPart(117.f)); ToggleScope(); });
		At(18.8f, [Fire]() { Fire(TEXT("wallbang body")); });
		At(20.5f, [this]() { ToggleScope(); LaunchCharacter(GetActorRightVector() * 500.f, true, false); });
		At(20.6f, [Fire]() { Fire(TEXT("scoped moving")); });
		At(22.3f, [this]() { LaunchCharacter(FVector(0.f, 0.f, 420.f), false, true); });
		At(22.5f, [Fire]() { Fire(TEXT("jump shot")); });
		At(24.2f, [this, Fire]() { if (CurrentWeapon) { CurrentWeapon->DebugEmpty(); } Fire(TEXT("empty mag + no reserve")); });
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("NetTest")))
	{
		// Client test: aim at the nearest other player and fire the AK, then throw a grenade at them.
		auto At = [this](float Time, TFunction<void()> Action)
		{
			FTimerHandle Handle;
			GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, Action]() { if (IsLocallyControlled()) { Action(); } }), Time, false);
		};
		auto AimAtOther = [this]()
		{
			for (TActorIterator<AFPSCharacter> It(GetWorld()); It; ++It)
			{
				if (*It != this && !It->bPlayerDead)
				{
					AimAt(It->GetActorLocation() + FVector(0.f, 0.f, 20.f));
					UE_LOG(LogTemp, Warning, TEXT("[NET] test aiming at %s dist %.0f"), *It->GetName(), FVector::Dist(It->GetActorLocation(), GetActorLocation()));
					return;
				}
			}
			UE_LOG(LogTemp, Warning, TEXT("[NET] test: no other player found"));
		};
		At(10.f, [this, AimAtOther]() { EquipSlot(0); AimAtOther(); });
		At(11.f, [this, AimAtOther]() { AimAtOther(); UE_LOG(LogTemp, Warning, TEXT("[NET] test fire")); StartFire(); });
		At(12.f, [this]() { StopFire(); });
		At(17.f, [this, AimAtOther]() { EquipSlot(4); AimAtOther(); StartFire(); StopFire(); UE_LOG(LogTemp, Warning, TEXT("[NET] test knife (out of range expected)")); });
		At(19.f, [this, AimAtOther]() { EquipSlot(6); AimAtOther(); if (CurrentWeapon) { CurrentWeapon->SetGrenadeButton(true, true); } });
		At(20.f, [this]() { if (CurrentWeapon) { CurrentWeapon->SetGrenadeButton(true, false); } UE_LOG(LogTemp, Warning, TEXT("[NET] test grenade")); });
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("DeathTest")) && HasAuthority())
	{
		FTimerHandle DeathHandle;
		GetWorldTimerManager().SetTimer(DeathHandle, FTimerDelegate::CreateWeakLambda(this, [this]()
		{
			FHitResult Hit;
			Hit.ImpactPoint = GetActorLocation() + FVector(0.f, 0.f, 40.f);
			UGameplayStatics::ApplyPointDamage(this, 120.f, GetActorForwardVector(), Hit, nullptr, this, UDamageType::StaticClass());
		}), 6.f, false);
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("GunAngleLog")))
	{
		FTimerHandle AngleHandle;
		GetWorldTimerManager().SetTimer(AngleHandle, this, &AFPSCharacter::GunAngle, 6.f, false);
	}

	CurrentHealth = MaxHealth;
	FirstPersonMeshBaseLocation = FirstPersonMesh->GetRelativeLocation();
	FirstPersonMeshBaseRotation = FirstPersonMesh->GetRelativeRotation().Quaternion();
	ApplyViewmodelSettings();

	ReturnToIdle();
	SetupLocalView();
	ViewmodelArms->SetSkinnedAssetAndUpdate(ViewmodelArmsMesh ? ViewmodelArmsMesh.Get() : FirstPersonMesh->GetSkeletalMeshAsset());
	if (ViewmodelArmsMesh && ViewmodelHiddenMaterial)
	{
		for (const int32 Slot : ViewmodelArmsHiddenSlots)
		{
			ViewmodelArms->SetMaterial(Slot, ViewmodelHiddenMaterial);
		}
	}
	for (const FName& Bone : FirstPersonHiddenBones)
	{
		ViewmodelArms->HideBoneByName(Bone, PBO_None);
	}


	TArray<TSubclassOf<AFPSWeapon>> Loadout = WeaponLoadout;
	if (Loadout.Num() == 0 && StarterWeaponClass)
	{
		Loadout.Add(StarterWeaponClass);
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	for (const TSubclassOf<AFPSWeapon>& WeaponClass : Loadout)
	{
		AFPSWeapon* Weapon = WeaponClass ? GetWorld()->SpawnActor<AFPSWeapon>(WeaponClass, FTransform::Identity, SpawnParams) : nullptr;
		if (!Weapon)
		{
			continue;
		}
		Weapon->AttachToHand(FirstPersonMesh, WeaponAttachSocket);
		Weapon->OnFired.AddUObject(this, &AFPSCharacter::OnWeaponFired);
		Weapon->OnReloadStarted.AddUObject(this, &AFPSCharacter::OnWeaponReloadStarted);
		Weapon->SetEquipped(false);
		Weapons.Add(Weapon);
	}

	// Body: rifle locomotion, upper-body fire and crouch for other players to see.
	GetMesh()->SetAnimInstanceClass(UFPSBodyAnimInstance::StaticClass());

	EquipSlot(FMath::Clamp(StartingWeaponSlot, 0, FMath::Max(Weapons.Num() - 1, 0)));
	if (GetLocalRole() == ROLE_SimulatedProxy)
	{
		// Another player's gun may have arrived before BeginPlay; show what they really hold.
		UpdateThirdPersonWeapon(ReplicatedSlot);
	}
}

void AFPSCharacter::EquipSlot(int32 Slot)
{
	if (!Weapons.IsValidIndex(Slot) || Slot == CurrentSlot || bPlayerDead)
	{
		return;
	}
	if (Weapons[Slot]->IsThrowable() && Weapons[Slot]->GetGrenadeCount() == 0)
	{
		return; // None of that grenade type left.
	}

	SetScoped(false);
	if (CurrentWeapon)
	{
		CurrentWeapon->SetEquipped(false);
	}

	LastSlot = CurrentSlot;
	CurrentSlot = Slot;
	CurrentWeapon = Weapons[Slot];
	CurrentWeapon->SetEquipped(true);
	// Every machine builds the third-person gun (the replicated slot only fires OnRep when it changes).
	UpdateThirdPersonWeapon(Slot);
	if (HasAuthority())
	{
		ReplicatedSlot = Slot;
	}
	else if (IsLocallyControlled())
	{
		ServerEquipSlot(Slot);
	}

	// Bring the new gun up from below, like a draw, and let the support hand settle onto it.
	GetWorldTimerManager().ClearTimer(TimerHandle_ReturnToIdle);
	ReturnToIdle();
	GunKick = FVector(0.f, 0.f, -12.f);
	LeftHandIKAlpha = 0.f;
	bGrenadeLeftArmShown = false;
	LastGrenadeState = -1;

	static const FName LeftClavicle(TEXT("clavicle_l"));
	if (CurrentWeapon->GetLeftHandMode() == ELeftHandMode::Hidden)
	{
		ViewmodelArms->HideBoneByName(LeftClavicle, PBO_None);
	}
	else if (!FirstPersonHiddenBones.Contains(LeftClavicle))
	{
		ViewmodelArms->UnHideBoneByName(LeftClavicle);
	}
}

void AFPSCharacter::EquipLastWeapon()
{
	EquipSlot(LastSlot);
}

void AFPSCharacter::SelectWeapon(int32 SlotNumber)
{
	EquipSlot(SlotNumber - 1);
}

void AFPSCharacter::OnSecondaryPressed()
{
	if (CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		CurrentWeapon->SetGrenadeButton(false, true);
	}
	else if (CurrentWeapon && CurrentWeapon->IsMelee())
	{
		if (!bPlayerDead) { CurrentWeapon->SetKnifeButton(false, true); }
	}
	else
	{
		ToggleScope();
	}
}

void AFPSCharacter::OnSecondaryReleased()
{
	if (CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		CurrentWeapon->SetGrenadeButton(false, false);
	}
	else if (CurrentWeapon && CurrentWeapon->IsMelee())
	{
		CurrentWeapon->SetKnifeButton(false, false);
	}
}

void AFPSCharacter::GrenadeDebug()
{
	for (AFPSWeapon* Weapon : Weapons)
	{
		if (Weapon && Weapon->IsThrowable())
		{
			Weapon->SetGrenadeDebug(!Weapon->IsGrenadeDebug());
		}
	}
}

void AFPSCharacter::UpdateGrenadePose(FVector& MotionLocation, FRotator& MotionRotation)
{
	if (!CurrentWeapon || !CurrentWeapon->IsThrowable())
	{
		ThrowPoseLocation = FVector::ZeroVector;
		ThrowPoseRotation = FRotator::ZeroRotator;
		return;
	}

	const EGrenadeState State = CurrentWeapon->GetGrenadeState();
	// Throwing and Release are one continuous swing (the release frame is inside it).
	const int32 PoseState = State == EGrenadeState::Release ? (int32)EGrenadeState::Throwing : (int32)State;
	if (PoseState != LastGrenadeState)
	{
		// Every state starts from wherever the arm is now, so nothing pops.
		LastGrenadeState = PoseState;
		ThrowPoseStartLocation = ThrowPoseLocation;
		ThrowPoseStartRotation = ThrowPoseRotation;
	}

	// Overhand and underhand key poses, blended by throw power.
	const float Over = FMath::Clamp((CurrentWeapon->GetGrenadePower() - 0.2f) / 0.8f, 0.f, 1.f);
	FVector TargetLocation = FVector::ZeroVector;
	FRotator TargetRotation = FRotator::ZeroRotator;
	float T = CurrentWeapon->GetGrenadeStateAlpha();
	if (State == EGrenadeState::Throwing || State == EGrenadeState::Release)
	{
		// One swing across both states: the release lands where it does in the montage.
		const float Release = CurrentWeapon->GetReleaseDelay(CurrentWeapon->GetThrowMode(), true);
		const float Recover = CurrentWeapon->GetRecoverDelay(CurrentWeapon->GetThrowMode(), true);
		const float Elapsed = CurrentWeapon->GetGrenadeStateTime() + (State == EGrenadeState::Release ? Release : 0.f);
		T = FMath::Clamp(Elapsed / FMath::Max(Recover, 0.01f), 0.f, 1.f);
	}
	float Curve = T;
	switch (State)
	{
	case EGrenadeState::Idle:
	{
		// Hold pose: grenade in the right hand, arm slightly lowered, a slow idle sway.
		const UFPSGrenadeData* D = CurrentWeapon->GetGrenadeData();
		const float Phase = MotionTime * D->IdleSwaySpeed * UE_TWO_PI;
		TargetLocation = FVector(0.f, 0.f, -3.f) + FVector(0.f, FMath::Sin(Phase * 0.5f), FMath::Sin(Phase)) * D->IdleSwayAmount;
		TargetRotation = FRotator(-4.f, 0.f, 0.f);
		Curve = FMath::InterpEaseInOut(0.f, 1.f, FMath::Min(CurrentWeapon->GetGrenadeStateTime() / 0.25f, 1.f), 2.f);
		break;
	}
	case EGrenadeState::PinPull:
	case EGrenadeState::Holding:
		// Overhand: arm raised up and back (kept on screen), grenade tipped back. Underhand: low and forward.
		TargetLocation = FMath::Lerp(FVector(4.f, 2.f, -14.f), FVector(-6.f, 7.f, 14.f), Over);
		TargetRotation = FRotator(-25.f, 0.f, 5.f) + (FRotator(24.f, 6.f, 12.f) - FRotator(-25.f, 0.f, 5.f)) * Over;
		Curve = FMath::InterpEaseInOut(0.f, 1.f, T, 2.f);
		break;
	case EGrenadeState::Throwing:
	case EGrenadeState::Release:
	{
		// Overhand: whips forward over the head and finishes low in front.
		TargetLocation = FMath::Lerp(FVector(22.f, -3.f, 10.f), FVector(26.f, -7.f, 2.f), Over);
		TargetRotation = FRotator(28.f, -5.f, 0.f) + (FRotator(-28.f, -10.f, -6.f) - FRotator(28.f, -5.f, 0.f)) * Over;
		// Back ease: snaps forward and overshoots for the follow-through.
		const float U = T - 1.f;
		Curve = 1.f + 2.7f * U * U * U + 1.7f * U * U;
		break;
	}
	case EGrenadeState::Recover:
		TargetLocation = FVector(10.f, -4.f, -28.f);
		TargetRotation = FRotator(-38.f, -8.f, 0.f);
		Curve = FMath::InterpEaseInOut(0.f, 1.f, T, 2.f);
		break;
	case EGrenadeState::Draw:
		Curve = 1.f - FMath::Pow(1.f - T, 3.f);
		break;
	default:
		Curve = FMath::InterpEaseInOut(0.f, 1.f, T, 2.f);
		break;
	}

	ThrowPoseLocation = ThrowPoseStartLocation + (TargetLocation - ThrowPoseStartLocation) * Curve;
	ThrowPoseRotation = ThrowPoseStartRotation + (TargetRotation - ThrowPoseStartRotation) * Curve;
	MotionLocation += ThrowPoseLocation;
	MotionRotation += ThrowPoseRotation;
}

void AFPSCharacter::UpdateKnifePose(FVector& MotionLocation, FRotator& MotionRotation)
{
	const UFPSKnifeData* D = CurrentWeapon->GetKnifeData();
	// Hold: subtle breathing; at full run the arm sits a little lower (walk bob comes from UpdateViewmodelMotion).
	const float Breath = FMath::Sin(MotionTime * D->BreathSpeed * UE_TWO_PI);
	const float RunAlpha = FMath::Clamp(GetVelocity().Size2D() / FMath::Max(D->MoveSpeed * D->SpeedUnitScale, 1.f), 0.f, 1.f);
	MotionLocation += FVector(0.f, 0.f, Breath * D->BreathAmount - RunAlpha * RunAlpha * D->RunLowerAmount);
	MotionRotation += FRotator(Breath * D->BreathAmount, 0.f, 0.f);

	struct FKey { float T; FVector L; FRotator R; };
	auto Sample = [&](const FKey* Keys, int32 Num, float T, float Mirror)
	{
		for (int32 i = 0; i + 1 < Num; ++i)
		{
			if (T <= Keys[i + 1].T)
			{
				const float A = (T - Keys[i].T) / FMath::Max(Keys[i + 1].T - Keys[i].T, KINDA_SMALL_NUMBER);
				const float S = A * A * (3.f - 2.f * A);
				FVector L = FMath::Lerp(Keys[i].L, Keys[i + 1].L, S);
				FRotator R = Keys[i].R + (Keys[i + 1].R - Keys[i].R) * S;
				// Mirrored for the right-to-left slash.
				L.Y *= Mirror;
				R.Yaw *= Mirror;
				R.Roll *= Mirror;
				MotionLocation += L;
				MotionRotation += R;
				return;
			}
		}
	};
	// Keys in fractions of the attack, location (fwd, right, up), rotation.
	static const FKey ViewSlashKeys[] = {
		{ 0.00f, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 0.f) },
		{ 0.22f, FVector(-3.f, 7.f, 7.f), FRotator(12.f, 18.f, 28.f) },
		{ 0.50f, FVector(14.f, -15.f, -7.f), FRotator(-16.f, -38.f, -42.f) },
		{ 1.00f, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 0.f) },
	};
	static const FKey ViewStabKeys[] = {
		{ 0.00f, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 0.f) },
		{ 0.30f, FVector(-9.f, 3.f, 4.f), FRotator(8.f, 6.f, 10.f) },   // wind-up: pulled back
		{ 0.42f, FVector(22.f, -3.f, 1.f), FRotator(-6.f, -4.f, 0.f) }, // thrust
		{ 0.60f, FVector(18.f, -2.f, 0.f), FRotator(-4.f, -3.f, 0.f) },
		{ 1.00f, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 0.f) },
	};
	static const FKey ViewInspectKeys[] = {
		{ 0.00f, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 0.f) },
		{ 0.20f, FVector(4.f, -6.f, 6.f), FRotator(10.f, -25.f, 0.f) },
		{ 0.50f, FVector(4.f, -6.f, 6.f), FRotator(10.f, -25.f, 180.f) }, // flipped in the hand
		{ 0.80f, FVector(4.f, -6.f, 6.f), FRotator(10.f, -25.f, 360.f) },
		{ 1.00f, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 360.f) },
	};
	const EKnifeState State = CurrentWeapon->GetKnifeState();
	const EKnifeAttack Attack = CurrentWeapon->GetKnifeAttack();
	const float T = CurrentWeapon->GetKnifeStateAlpha();
	if (State == EKnifeState::Inspect)
	{
		Sample(ViewInspectKeys, UE_ARRAY_COUNT(ViewInspectKeys), T, 1.f);
	}
	else if (Attack == EKnifeAttack::Stab)
	{
		Sample(ViewStabKeys, UE_ARRAY_COUNT(ViewStabKeys), T, 1.f);
	}
	else if (Attack == EKnifeAttack::SlashA || Attack == EKnifeAttack::SlashB)
	{
		Sample(ViewSlashKeys, UE_ARRAY_COUNT(ViewSlashKeys), T, Attack == EKnifeAttack::SlashB ? -1.f : 1.f);
	}
}

void AFPSCharacter::SetScoreboardVisible(bool bVisible)
{
	const APlayerController* PC = Cast<APlayerController>(GetController());
	if (AFPSHUD* HUD = PC ? PC->GetHUD<AFPSHUD>() : nullptr)
	{
		HUD->bShowScoreboard = bVisible;
	}
}

void AFPSCharacter::TogglePauseMenu()
{
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		StopFire();
		SFPSPauseMenu::Toggle(PC);
	}
}

void AFPSCharacter::Inspect()
{
	if (CurrentWeapon && CurrentWeapon->IsMelee() && !bPlayerDead)
	{
		CurrentWeapon->KnifeInspect();
	}
}

void AFPSCharacter::ToggleScope()
{
	const int32 Levels = CurrentWeapon ? CurrentWeapon->GetNumZoomLevels() : 0;
	SetZoomLevel(Levels > 0 ? (ZoomLevel + 1) % (Levels + 1) : 0);
}

void AFPSCharacter::SetScoped(bool bNewScoped)
{
	SetZoomLevel(bNewScoped ? 1 : 0);
}

void AFPSCharacter::SetZoomLevel(int32 NewLevel)
{
	// No scoping without a scope, while reloading, or while the bolt is still cycling (rescope by hand after).
	if (NewLevel > 0 && (!CurrentWeapon || CurrentWeapon->GetNumZoomLevels() <= 0 || CurrentWeapon->IsReloading() || CurrentWeapon->IsBoltCycling()))
	{
		if (CurrentWeapon && CurrentWeapon->IsBoltCycling())
		{
			UE_LOG(LogTemp, Warning, TEXT("[SNIPER] scope blocked during bolt time=%.3f"), GetWorld()->TimeSeconds);
		}
		NewLevel = 0;
	}
	if (NewLevel == ZoomLevel)
	{
		return;
	}
	if (CurrentWeapon)
	{
		CurrentWeapon->PlayScopeSound(NewLevel > ZoomLevel);
	}
	ZoomFromFOV = FirstPersonCamera->FieldOfView;
	ZoomToFOV = NewLevel > 0 ? CurrentWeapon->GetZoomFOV(NewLevel) : 90.f;
	ZoomStartTime = GetWorld()->TimeSeconds;
	ZoomLevel = NewLevel;
	bScoped = ZoomLevel > 0;
	if (CurrentWeapon && CurrentWeapon->GetNumZoomLevels() > 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[SNIPER] zoom %d fov %.0f time=%.3f"), ZoomLevel, ZoomToFOV, GetWorld()->TimeSeconds);
	}
	ViewmodelArms->SetVisibility(!bScoped, true);
	if (CurrentWeapon)
	{
		CurrentWeapon->SetModelHidden(bScoped);
	}
}

void AFPSCharacter::ShowHitMarker(bool bHeadshot)
{
	HitMarkerTime = GetWorld()->TimeSeconds;
	bHitMarkerHead = bHeadshot;
	// The shooter hears a confirmation when they land a headshot (works for host and joined players).
	if (bHeadshot)
	{
		if (USoundBase* Confirm = LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/Player/Headshot_Confirm.Headshot_Confirm"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			FPSPlayOwnerSound2D(this, Confirm);
		}
	}
}

float AFPSCharacter::GetHitMarkerAge() const
{
	return GetWorld()->TimeSeconds - HitMarkerTime;
}

void AFPSCharacter::AimAt(const FVector& Target)
{
	if (Controller)
	{
		Controller->SetControlRotation((Target - FirstPersonCamera->GetComponentLocation()).Rotation());
	}
}

void AFPSCharacter::SpawnDummy(int32 bWithWall)
{
	const FVector Forward = FRotator(0.f, GetControlRotation().Yaw, 0.f).Vector();
	FVector Feet = GetActorLocation() + Forward * 1500.f;
	FHitResult Ground;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(DummyGround), false, this);
	if (GetWorld()->LineTraceSingleByChannel(Ground, Feet + FVector(0.f, 0.f, 500.f), Feet - FVector(0.f, 0.f, 2000.f), ECC_Visibility, Params))
	{
		Feet = Ground.ImpactPoint;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	GetWorld()->SpawnActor<AFPSTargetDummy>(AFPSTargetDummy::StaticClass(), Feet, (-Forward).Rotation(), SpawnParams);
	if (bWithWall)
	{
		// 10 cm thick wall halfway to the dummy, for wallbang tests.
		static UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		const FVector WallLocation = GetActorLocation() + Forward * 750.f;
		if (AStaticMeshActor* Wall = GetWorld()->SpawnActor<AStaticMeshActor>(FVector(WallLocation.X, WallLocation.Y, Feet.Z + 150.f), Forward.Rotation(), SpawnParams))
		{
			Wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
			Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
			Wall->SetActorScale3D(FVector(0.1f, 3.f, 3.f));
			Wall->Tags.Add(TEXT("TestWall"));
		}
	}
	UE_LOG(LogTemp, Warning, TEXT("[DUMMY] spawned at %s wall=%d"), *Feet.ToString(), bWithWall);
}

void AFPSCharacter::SniperDebug()
{
	for (AFPSWeapon* Weapon : Weapons)
	{
		if (Weapon && Weapon->GetNumZoomLevels() > 0)
		{
			Weapon->SetWeaponDebug(!Weapon->IsWeaponDebug());
		}
	}
}

void AFPSCharacter::OnWeaponReloadStarted()
{
	if (IsLocallyControlled())
	{
		if (HasAuthority())
		{
			MulticastReloadFX();
		}
		else
		{
			ServerReloadFX();
		}
	}
	SetScoped(false);
	UAnimationAsset* Anim = CurrentWeapon && CurrentWeapon->GetReloadAnim() ? CurrentWeapon->GetReloadAnim() : FirstPersonReloadAnim.Get();
	PlayFirstPersonAction(Anim);
}

UAnimationAsset* AFPSCharacter::GetActiveIdleAnim() const
{
	if (CurrentWeapon && CurrentWeapon->IsThrowable() && CurrentWeapon->GetGrenadeData()->FirstPersonHoldLoop)
	{
		return CurrentWeapon->GetGrenadeData()->FirstPersonHoldLoop;
	}
	return CurrentWeapon && CurrentWeapon->GetIdleAnim() ? CurrentWeapon->GetIdleAnim() : FirstPersonIdleAnim.Get();
}

void AFPSCharacter::OnWeaponFired()
{
	GunKick.X = FMath::Max(GunKick.X - GunKickBack, -GunKickBack * 2.5f);
	GunKick.Z = FMath::Min(GunKick.Z + GunKickUp, GunKickUp * 2.5f);
	PlayFirstPersonAction(FirstPersonFireAnim);
}

void AFPSCharacter::PlayFirstPersonAction(UAnimationAsset* Anim)
{
	// Additive sequences need a base pose to layer on; played alone they collapse the mesh.
	const UAnimSequenceBase* Sequence = Cast<UAnimSequenceBase>(Anim);
	if (!Sequence || Sequence->IsValidAdditive())
	{
		return;
	}

	FirstPersonMesh->PlayAnimation(Anim, false);
	GetWorldTimerManager().SetTimer(TimerHandle_ReturnToIdle, this, &AFPSCharacter::ReturnToIdle, Anim->GetPlayLength(), false);
}

void AFPSCharacter::ReturnToIdle()
{
	if (UAnimationAsset* Idle = GetActiveIdleAnim())
	{
		FirstPersonMesh->PlayAnimation(Idle, true);
	}
}

void AFPSCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	// Esc: in-game menu (resume / restart match / main menu / quit). While it is open the menu itself handles Esc.
	PlayerInputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AFPSCharacter::TogglePauseMenu);
	// Tab (held): scoreboard.
	PlayerInputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &AFPSCharacter::ShowScoreboard);
	PlayerInputComponent->BindKey(EKeys::Tab, IE_Released, this, &AFPSCharacter::HideScoreboard);

	if (UEnhancedInputComponent* EnhancedInput = Cast<UEnhancedInputComponent>(PlayerInputComponent))
	{
		if (MoveAction)   EnhancedInput->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AFPSCharacter::Move);
		if (LookAction)   EnhancedInput->BindAction(LookAction, ETriggerEvent::Triggered, this, &AFPSCharacter::Look);
		if (JumpAction)
		{
			EnhancedInput->BindAction(JumpAction, ETriggerEvent::Started, this, &AFPSCharacter::StartJump);
			EnhancedInput->BindAction(JumpAction, ETriggerEvent::Completed, this, &AFPSCharacter::StopJump);
		}
		if (FireAction)
		{
			EnhancedInput->BindAction(FireAction, ETriggerEvent::Started, this, &AFPSCharacter::StartFire);
			EnhancedInput->BindAction(FireAction, ETriggerEvent::Completed, this, &AFPSCharacter::StopFire);
		}
		if (ReloadAction) EnhancedInput->BindAction(ReloadAction, ETriggerEvent::Started, this, &AFPSCharacter::Reload);
		if (WeaponSlot1Action) EnhancedInput->BindAction(WeaponSlot1Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 0);
		if (WeaponSlot2Action) EnhancedInput->BindAction(WeaponSlot2Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 1);
		if (WeaponSlot3Action) EnhancedInput->BindAction(WeaponSlot3Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 2);
		if (WeaponSlot4Action) EnhancedInput->BindAction(WeaponSlot4Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 3);
		if (WeaponSlot5Action) EnhancedInput->BindAction(WeaponSlot5Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 4);
		if (WeaponSlot6Action) EnhancedInput->BindAction(WeaponSlot6Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 5);
		if (WeaponSlot7Action) EnhancedInput->BindAction(WeaponSlot7Action, ETriggerEvent::Started, this, &AFPSCharacter::EquipSlot, 6);
		if (ScopeAction)
		{
			EnhancedInput->BindAction(ScopeAction, ETriggerEvent::Started, this, &AFPSCharacter::OnSecondaryPressed);
			EnhancedInput->BindAction(ScopeAction, ETriggerEvent::Completed, this, &AFPSCharacter::OnSecondaryReleased);
		}
		if (ThirdPersonAction) EnhancedInput->BindAction(ThirdPersonAction, ETriggerEvent::Started, this, &AFPSCharacter::ThirdPerson);
		if (LastWeaponAction)EnhancedInput->BindAction(LastWeaponAction, ETriggerEvent::Started, this, &AFPSCharacter::EquipLastWeapon);
		if (InspectAction) EnhancedInput->BindAction(InspectAction, ETriggerEvent::Started, this, &AFPSCharacter::Inspect);
		if (WalkAction)
		{
			EnhancedInput->BindAction(WalkAction, ETriggerEvent::Started, this, &AFPSCharacter::StartWalk);
			EnhancedInput->BindAction(WalkAction, ETriggerEvent::Completed, this, &AFPSCharacter::StopWalk);
		}
		if (CrouchAction)
		{
			EnhancedInput->BindAction(CrouchAction, ETriggerEvent::Started, this, &AFPSCharacter::StartCrouch);
			EnhancedInput->BindAction(CrouchAction, ETriggerEvent::Completed, this, &AFPSCharacter::StopCrouch);
		}
	}
}

void AFPSCharacter::UpdateFootsteps(float DeltaSeconds)
{
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	const float Speed = GetVelocity().Size2D();
	if (bPlayerDead || !Move || !Move->IsMovingOnGround() || bIsCrouched || Speed < WalkSpeed + 40.f)
	{
		// Half a stride already "taken", so the first step after starting to run comes quickly.
		StepDistance = 80.f;
		return;
	}
	if (FootstepSounds.Num() == 0)
	{
		for (int32 i = 1; i <= 4; ++i)
		{
			const FString Path = FString::Printf(TEXT("/Game/Audio/Footsteps/Footstep_%02d.Footstep_%02d"), i, i);
			if (USoundBase* Sound = LoadObject<USoundBase>(nullptr, *Path))
			{
				FootstepSounds.Add(Sound);
			}
		}
		if (FootstepSounds.Num() == 0)
		{
			return;
		}
	}
	StepDistance += Speed * DeltaSeconds;
	if (StepDistance < 160.f)
	{
		return;
	}
	StepDistance = 0.f;
	const FVector Feet = GetActorLocation() - FVector(0.f, 0.f, GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	// What the feet are on: metal (containers, drums) has its own steps.
	FHitResult Ground;
	FCollisionQueryParams GroundParams(SCENE_QUERY_STAT(Footstep), false, this);
	GroundParams.bReturnPhysicalMaterial = true;
	const bool bMetal = GetWorld()->LineTraceSingleByChannel(Ground, Feet + FVector(0.f, 0.f, 10.f), Feet - FVector(0.f, 0.f, 40.f), ECC_Visibility, GroundParams)
		&& FPSSurface::Of(Ground) == FPSSurface::Metal;
	if (bMetal && MetalFootstepSounds.Num() == 0)
	{
		for (int32 i = 1; i <= 4; ++i)
		{
			const FString Path = FString::Printf(TEXT("/Game/Audio/Surfaces/Footstep_Metal_%02d.Footstep_Metal_%02d"), i, i);
			if (USoundBase* Sound = LoadObject<USoundBase>(nullptr, *Path))
			{
				MetalFootstepSounds.Add(Sound);
			}
		}
	}
	const TArray<TObjectPtr<USoundBase>>& Steps = bMetal && MetalFootstepSounds.Num() > 0 ? MetalFootstepSounds : FootstepSounds;
	int32 Index = FMath::RandRange(0, Steps.Num() - 1);
	if (Index == LastStepIndex && Steps.Num() > 1)
	{
		Index = (Index + 1) % Steps.Num();
	}
	LastStepIndex = Index;
	const float Pitch = FMath::FRandRange(0.92f, 1.08f);
	FPSNoise::Report(this, Feet, bMetal ? 0.45f : 0.3f, FPSNoise::Footstep);
	if (FPSIsLocalHuman(this))
	{
		// Your own steps: not 3D, so they sound the same in both ears whichever way you move.
		FPSPlayOwnerSound2D(this, Steps[Index], bMetal ? 0.55f : 0.45f, Pitch);
	}
	else
	{
		UGameplayStatics::PlaySoundAtLocation(this, Steps[Index], Feet, FRotator::ZeroRotator, 1.f, Pitch, 0.f, FPSGetAttenuation(200.f, 2000.f));
	}
}

void AFPSCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (ShakeAge < 0.5f && ShakeStrength > 0.f)
	{
		// Explosion shake: random jolts that die away over half a second.
		ShakeAge += DeltaSeconds;
		const float Amount = ShakeStrength * FMath::Square(FMath::Max(0.f, 1.f - ShakeAge / 0.5f)) * 2.5f;
		AddViewPunch(FRotator(FMath::FRandRange(-1.f, 1.f) * Amount, FMath::FRandRange(-1.f, 1.f) * Amount, FMath::FRandRange(-1.f, 1.f) * Amount * 0.5f));
	}
	UpdateFootsteps(DeltaSeconds);

	ViewPunch = FMath::RInterpTo(ViewPunch, FRotator::ZeroRotator, DeltaSeconds, ViewPunchRecoverySpeed);
	GunKick = FMath::VInterpTo(GunKick, FVector::ZeroVector, DeltaSeconds, GunKickRecoverySpeed);
	FVector WeaponOffset = FVector::ZeroVector;
	FQuat WeaponRotation = FQuat::Identity;
	if (CurrentWeapon)
	{
		WeaponOffset = CurrentWeapon->GetViewmodelLocationOffset();
		WeaponRotation = CurrentWeapon->GetViewmodelRotationOffset().Quaternion();
	}
	// Weapon rotation offset pivots the whole viewmodel around the eye (camera origin), then the location offset shifts it.
	FVector MotionLocation;
	FRotator MotionRotation;
	UpdateViewmodelMotion(DeltaSeconds, MotionLocation, MotionRotation);
	UpdateGrenadePose(MotionLocation, MotionRotation);
	if (CurrentWeapon && CurrentWeapon->IsBoltCycling() && !bScoped)
	{
		// Bolt cycle: hand lifts the bolt, pulls back, pushes forward and locks it down.
		const float A = CurrentWeapon->GetBoltAlpha();
		auto Smooth = [](float E0, float E1, float X) { const float T = FMath::Clamp((X - E0) / (E1 - E0), 0.f, 1.f); return T * T * (3.f - 2.f * T); };
		const float Lift = Smooth(0.f, 0.2f, A) - Smooth(0.75f, 0.95f, A);
		const float Back = Smooth(0.25f, 0.42f, A) - Smooth(0.5f, 0.7f, A);
		MotionLocation += FVector(-6.f * Back, 1.5f * Lift, -3.f * Lift);
		MotionRotation += FRotator(4.f * Lift, 3.f * Lift, -14.f * Lift);
	}
	{
		// Scope zoom: quick ease-out FOV change. No breathing sway: the scoped view stays still.
		const float ZoomAlpha = FMath::Clamp((GetWorld()->TimeSeconds - ZoomStartTime) / 0.1f, 0.f, 1.f);
		const float Eased = 1.f - FMath::Square(1.f - ZoomAlpha);
		FirstPersonCamera->SetFieldOfView(FMath::Lerp(ZoomFromFOV, ZoomToFOV, Eased));
		ScopeSway = FRotator::ZeroRotator;
		const float BaseSpeed = bIsWalking ? WalkSpeed : RunSpeed;
		if (CurrentWeapon && CurrentWeapon->IsMelee())
		{
			// Knife out: faster than any gun; walking keeps the same walk/run ratio.
			const UFPSKnifeData* KD = CurrentWeapon->GetKnifeData();
			GetCharacterMovement()->MaxWalkSpeed = KD->MoveSpeed * KD->SpeedUnitScale * (bIsWalking ? WalkSpeed / FMath::Max(RunSpeed, 1.f) : 1.f);
		}
		else
		{
			GetCharacterMovement()->MaxWalkSpeed = BaseSpeed * (CurrentWeapon ? CurrentWeapon->GetMoveSpeedScale(bScoped) : 1.f);
		}
	}
	if (CurrentWeapon && CurrentWeapon->IsMelee())
	{
		UpdateKnifePose(MotionLocation, MotionRotation);
	}
	const FQuat MotionQuat = MotionRotation.Quaternion();
	const FVector AnchorLocation = FirstPersonMeshBaseLocation + GetViewmodelOffset() + GunKick;
	FirstPersonMesh->SetRelativeLocationAndRotation(
		MotionQuat.RotateVector(WeaponRotation.RotateVector(AnchorLocation) + WeaponOffset) + MotionLocation,
		MotionQuat * WeaponRotation * FirstPersonMeshBaseRotation);
	UpdateViewmodelArms(DeltaSeconds);
	if (CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		// The left arm only appears to pull the pin, and stays until it has blended back off the grenade.
		static const FName LeftClavicle(TEXT("clavicle_l"));
		const bool bWantArm = CurrentWeapon->GetGrenadeState() == EGrenadeState::PinPull || LeftHandIKAlpha > 0.05f;
		if (bWantArm != bGrenadeLeftArmShown)
		{
			bGrenadeLeftArmShown = bWantArm;
			if (bWantArm) { ViewmodelArms->UnHideBoneByName(LeftClavicle); }
			else { ViewmodelArms->HideBoneByName(LeftClavicle, PBO_None); }
		}
	}
	if (Controller)
	{
		FirstPersonCamera->SetWorldRotation(Controller->GetControlRotation() + ViewPunch + ScopeSway);
	}
}

void AFPSCharacter::UpdateViewmodelMotion(float DeltaSeconds, FVector& OutLocation, FRotator& OutRotation)
{
	MotionTime += DeltaSeconds;

	// Sway: the gun lags behind mouse movement, then settles back.
	FRotator TargetSway = FRotator::ZeroRotator;
	if (Controller && DeltaSeconds > KINDA_SMALL_NUMBER)
	{
		const FRotator Control = Controller->GetControlRotation();
		const FRotator Delta = (Control - LastControlRotation).GetNormalized();
		LastControlRotation = Control;
		TargetSway.Yaw = FMath::Clamp(-Delta.Yaw / DeltaSeconds * SwayAmount * 0.016f, -SwayMax, SwayMax);
		TargetSway.Pitch = FMath::Clamp(-Delta.Pitch / DeltaSeconds * SwayAmount * 0.016f, -SwayMax, SwayMax);
		TargetSway.Roll = TargetSway.Yaw * 0.5f;
	}
	SwayRotation = FMath::RInterpTo(SwayRotation, TargetSway, DeltaSeconds, SwaySmoothing);

	// Walk bob: figure-eight scaled by ground speed; slower and smaller when walking with Shift.
	const FVector Velocity = GetVelocity();
	const float Speed = FVector(Velocity.X, Velocity.Y, 0.f).Size();
	const bool bOnGround = GetCharacterMovement() && GetCharacterMovement()->IsMovingOnGround();
	const float TargetWeight = bOnGround ? FMath::Clamp(Speed / 250.f, 0.f, 1.f) : 0.f;
	BobWeight = FMath::FInterpTo(BobWeight, TargetWeight, DeltaSeconds, 8.f);
	BobPhase += DeltaSeconds * BobFrequency * 2.f * PI * FMath::Max(BobWeight, 0.2f);
	const float Bob = BobAmount * BobWeight;
	const FVector BobOffset(0.f, FMath::Sin(BobPhase) * Bob, -FMath::Abs(FMath::Cos(BobPhase)) * Bob * 0.8f);

	// Idle breathing: slow vertical drift that fades out while moving.
	const float Breath = BreathAmount * (1.f - BobWeight);
	const FVector BreathOffset(0.f, FMath::Sin(MotionTime * 0.9f) * Breath * 0.5f, FMath::Sin(MotionTime * 1.6f) * Breath);

	// Landing/air: drop the gun slightly while falling.
	const float AirDrop = bOnGround ? 0.f : FMath::Clamp(-Velocity.Z / 600.f, -1.f, 1.f) * 1.f;

	OutLocation = BobOffset + BreathOffset + FVector(0.f, 0.f, AirDrop);
	OutRotation = SwayRotation + FRotator(0.f, 0.f, FMath::Sin(BobPhase) * Bob * 0.8f);
}

void AFPSCharacter::LookPitch(float Pitch)
{
	if (Controller)
	{
		FRotator Rot = Controller->GetControlRotation();
		Rot.Pitch = Pitch;
		Controller->SetControlRotation(Rot);
	}
}

void AFPSCharacter::GunAngle()
{
	if (!CurrentWeapon || !CurrentWeapon->GetWeaponMesh())
	{
		return;
	}
	const FVector Barrel = CurrentWeapon->GetWeaponMesh()->GetSocketQuaternion(TEXT("Muzzle")).GetForwardVector();
	const FVector Local = FirstPersonCamera->GetComponentQuat().UnrotateVector(Barrel);
	const float Up = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Local.Z, -1.f, 1.f)));
	const float Side = FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X));
	const FString Msg = FString::Printf(TEXT("[GUNANGLE] barrel %.1f deg %s, %.1f deg %s of view"),
		FMath::Abs(Up), Up >= 0.f ? TEXT("up") : TEXT("down"), FMath::Abs(Side), Side >= 0.f ? TEXT("right") : TEXT("left"));
	UE_LOG(LogTemp, Warning, TEXT("%s"), *Msg);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 8.f, FColor::Yellow, Msg);
	}
}

void AFPSCharacter::ThirdPerson()
{
	bThirdPerson = !bThirdPerson;
	FirstPersonCamera->SetActive(!bThirdPerson);
	ThirdPersonCamera->SetActive(bThirdPerson);
	// Hide the body so it doesn't block the view of the hands and gun.
	GetMesh()->SetVisibility(!bThirdPerson, false);
	ApplyViewModeToPrimitives();
}

void AFPSCharacter::ApplyViewModeToPrimitives()
{
	// First-person primitives are squashed/projected for the first-person camera; draw them as normal
	// world geometry while looking from the third-person camera so the hold can be judged.
	const EFirstPersonPrimitiveType Type = bThirdPerson ? EFirstPersonPrimitiveType::None : EFirstPersonPrimitiveType::FirstPerson;
	ViewmodelArms->SetFirstPersonPrimitiveType(Type);
	if (ViewmodelSleeves)
	{
		ViewmodelSleeves->SetFirstPersonPrimitiveType(Type);
	}
	for (AFPSWeapon* Weapon : Weapons)
	{
		if (!Weapon)
		{
			continue;
		}
		TArray<UPrimitiveComponent*> Prims;
		Weapon->GetComponents<UPrimitiveComponent>(Prims);
		for (UPrimitiveComponent* Prim : Prims)
		{
			Prim->SetFirstPersonPrimitiveType(Type);
		}
	}
}

void AFPSCharacter::AddViewPunch(const FRotator& Kick)
{
	ViewPunch += Kick;
}

float AFPSCharacter::GetCameraFOV() const
{
	return FirstPersonCamera->FieldOfView;
}

void AFPSCharacter::UpdateViewmodelArms(float DeltaSeconds)
{
	ViewmodelArms->CopyPoseFromSkeletalComponent(FirstPersonMesh);
	if (ViewmodelArms->GetSkinnedAsset() != FirstPersonMesh->GetSkinnedAsset() && ViewmodelArms->GetSkinnedAsset())
	{
		// A different skeleton (the survivalist's UE4 rig): local copies put the shoulders on another spine
		// bone, so place every shared bone where the first-person rig has it (both share one component space).
		const FReferenceSkeleton& RefSkel = ViewmodelArms->GetSkinnedAsset()->GetRefSkeleton();
		for (int32 i = 0; i < RefSkel.GetNum(); ++i) // parents come before children
		{
			const FName Bone = RefSkel.GetBoneName(i);
			if (FirstPersonMesh->GetBoneIndex(Bone) != INDEX_NONE)
			{
				ViewmodelArms->SetBoneTransformByName(Bone, FirstPersonMesh->GetSocketTransform(Bone, RTS_Component), EBoneSpaces::ComponentSpace);
			}
		}
	}

	const bool bWantIK = CurrentWeapon && !CurrentWeapon->IsReloading() && (CurrentWeapon->GetLeftHandMode() == ELeftHandMode::IKGrip
		|| (CurrentWeapon->IsThrowable() && CurrentWeapon->GetGrenadeState() == EGrenadeState::PinPull));
	LeftHandIKAlpha = FMath::FInterpTo(LeftHandIKAlpha, bWantIK ? 1.f : 0.f, DeltaSeconds, LeftHandIKBlendSpeed);
	if (!CurrentWeapon || LeftHandIKAlpha <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	const USkeletalMeshComponent* WeaponMesh = CurrentWeapon->GetWeaponMesh();

	// Preferred: the weapon defines exactly where (and how turned) the support hand sits on it.
	FTransform WeaponGripWorld;
	const bool bWeaponGrip = CurrentWeapon->GetLeftHandGripWorld(WeaponGripWorld);
	if (!bWeaponGrip && !WeaponMesh->DoesSocketExist(LeftHandIKSocket))
	{
		return;
	}

	static const FName UpperArm(TEXT("upperarm_l"));
	static const FName LowerArm(TEXT("lowerarm_l"));
	static const FName Hand(TEXT("hand_l"));

	FTransform RootTM = ViewmodelArms->GetBoneTransformByName(UpperArm, EBoneSpaces::ComponentSpace);
	FTransform JointTM = ViewmodelArms->GetBoneTransformByName(LowerArm, EBoneSpaces::ComponentSpace);
	FTransform EndTM = ViewmodelArms->GetBoneTransformByName(Hand, EBoneSpaces::ComponentSpace);

	const FTransform ComponentToWorld = ViewmodelArms->GetComponentTransform();
	FVector TargetLocation;
	FVector BarrelDir = FirstPersonCamera->GetForwardVector();
	if (bWeaponGrip)
	{
		TargetLocation = WeaponGripWorld.GetLocation();
	}
	else
	{
		// Fallback for weapons without a grip transform: rifle socket plus camera-relative offsets.
		TargetLocation = (FTransform(LeftHandIKOffset) * WeaponMesh->GetSocketTransform(LeftHandIKSocket, RTS_World)).GetLocation();
		if (WeaponMesh->DoesSocketExist(TEXT("Muzzle")))
		{
			BarrelDir = (WeaponMesh->GetSocketLocation(TEXT("Muzzle")) - TargetLocation).GetSafeNormal();
			const FVector Down = -FirstPersonCamera->GetUpVector();
			TargetLocation += BarrelDir * LeftHandForwardOnBarrel + Down * LeftHandBelowBarrel + FirstPersonCamera->GetRightVector() * LeftHandRight;
		}
	}
	if (bKeepAnimatedHandShape)
	{
		// The animated hand is turned differently than the baked grip, so nudge it (camera space: X fwd, Y right, Z up).
		TargetLocation += FirstPersonCamera->GetForwardVector() * AnimatedHandOffset.X
			+ FirstPersonCamera->GetRightVector() * AnimatedHandOffset.Y
			+ FirstPersonCamera->GetUpVector() * AnimatedHandOffset.Z;
	}
	const FVector TargetCS = ComponentToWorld.InverseTransformPosition(TargetLocation);
	const FVector Effector = FMath::Lerp(EndTM.GetLocation(), TargetCS, LeftHandIKAlpha);

	// Elbow points down (and slightly out to the left) so the forearm rises from the bottom of the screen like CS2.
	const FVector PoleDirWorld = (-FirstPersonCamera->GetUpVector() * 1.f - FirstPersonCamera->GetRightVector() * 0.35f).GetSafeNormal();
	const FVector Pole = JointTM.GetLocation() + ComponentToWorld.InverseTransformVectorNoScale(PoleDirWorld) * 50.f;

	// Drop the left shoulder (torso is hidden) so the arm enters from the bottom of the screen instead of past the lens.
	const FVector ShoulderShiftWorld = -FirstPersonCamera->GetUpVector() * LeftShoulderDrop - FirstPersonCamera->GetRightVector() * LeftShoulderOut;
	RootTM.AddToTranslation(ComponentToWorld.InverseTransformVectorNoScale(ShoulderShiftWorld) * LeftHandIKAlpha);

	const FQuat AnimHandRotation = EndTM.GetRotation();
	AnimationCore::SolveTwoBoneIK(RootTM, JointTM, EndTM, Pole, Effector, false, 1.f, 1.f);
	const FQuat TargetHandRotation = bWeaponGrip
		? ComponentToWorld.InverseTransformRotation(WeaponGripWorld.GetRotation())
		: JointTM.GetRotation();
	// Either keep the animation's own hand shape (only moved onto the gun) or turn it to the weapon's grip.
	EndTM.SetRotation(bKeepAnimatedHandShape ? AnimHandRotation : FQuat::Slerp(AnimHandRotation, TargetHandRotation, LeftHandIKAlpha));

	ViewmodelArms->SetBoneTransformByName(UpperArm, RootTM, EBoneSpaces::ComponentSpace);
	ViewmodelArms->SetBoneTransformByName(LowerArm, JointTM, EBoneSpaces::ComponentSpace);
	ViewmodelArms->SetBoneTransformByName(Hand, EndTM, EBoneSpaces::ComponentSpace);

	if (!bKeepAnimatedHandShape)
	{
		PoseLeftHandGrip(BarrelDir, !bWeaponGrip);
	}

	// Prints the fallback hand pose in weapon space once, so it can be stored on the weapon as its LeftHandGrip.
	if (!bWeaponGrip && !bLoggedLeftHandGrip && LeftHandIKAlpha > 0.99f && GetWorld()->GetTimeSeconds() > 3.f)
	{
		bLoggedLeftHandGrip = true;
		const FTransform HandWorld = ViewmodelArms->GetBoneTransformByName(Hand, EBoneSpaces::WorldSpace);
		const FTransform HandInWeapon = HandWorld.GetRelativeTransform(WeaponMesh->GetComponentTransform());
		const FRotator R = HandInWeapon.Rotator();
		const FVector L = HandInWeapon.GetLocation();
		UE_LOG(LogTemp, Warning, TEXT("[GRIPBAKE] %.4f %.4f %.4f %.4f %.4f %.4f"), L.X, L.Y, L.Z, R.Pitch, R.Yaw, R.Roll);
	}
}

void AFPSCharacter::PoseLeftHandGrip(const FVector& BarrelDirWorld, bool bOrientHand)
{
	const EBoneSpaces::Type CS = EBoneSpaces::ComponentSpace;
	auto BoneLoc = [this, CS](const TCHAR* Name) { return ViewmodelArms->GetBoneTransformByName(FName(Name), CS).GetLocation(); };

	static const FName Hand(TEXT("hand_l"));
	FTransform HandTM = ViewmodelArms->GetBoneTransformByName(Hand, CS);

	// Measure the hand's own axes from its bones so we don't depend on the skeleton's axis conventions.
	const FVector FingerDir = BoneLoc(TEXT("middle_01_l")) - HandTM.GetLocation();
	const FVector AcrossDir = BoneLoc(TEXT("index_01_l")) - BoneLoc(TEXT("pinky_01_l"));
	if (bOrientHand && !FingerDir.IsNearlyZero() && !AcrossDir.IsNearlyZero())
	{
		// Left hand under the handguard: fingers wrap up the right side, index finger towards the muzzle -> palm faces up.
		const FTransform ComponentToWorld = ViewmodelArms->GetComponentTransform();
		const FVector DesiredFingerWorld = FirstPersonCamera->GetRightVector() * (1.f - LeftFingerUpBias) + FirstPersonCamera->GetUpVector() * LeftFingerUpBias;
		const FVector DesiredFinger = ComponentToWorld.InverseTransformVectorNoScale(DesiredFingerWorld);
		const FVector DesiredAcross = ComponentToWorld.InverseTransformVectorNoScale(BarrelDirWorld);

		const FQuat CurrentBasis = FRotationMatrix::MakeFromXY(FingerDir, AcrossDir).ToQuat();
		const FQuat DesiredBasis = FRotationMatrix::MakeFromXY(DesiredFinger, DesiredAcross).ToQuat();
		const FQuat Delta = FQuat::Slerp(FQuat::Identity, DesiredBasis * CurrentBasis.Inverse(), LeftHandIKAlpha);
		HandTM.SetRotation(Delta * HandTM.GetRotation());
		ViewmodelArms->SetBoneTransformByName(Hand, HandTM, CS);
	}

	static const TCHAR* Fingers[] = { TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };
	const float CurlRadians = FMath::DegreesToRadians(LeftFingerCurl * LeftHandIKAlpha);
	for (const TCHAR* Finger : Fingers)
	{
		const FName Seg1(*FString::Printf(TEXT("%s_01_l"), Finger));
		const FName Seg2(*FString::Printf(TEXT("%s_02_l"), Finger));
		const FName Seg3(*FString::Printf(TEXT("%s_03_l"), Finger));

		// Bend further in the direction the animation already bends the finger.
		const FVector P1 = ViewmodelArms->GetBoneTransformByName(Seg1, CS).GetLocation();
		const FVector P2 = ViewmodelArms->GetBoneTransformByName(Seg2, CS).GetLocation();
		const FVector P3 = ViewmodelArms->GetBoneTransformByName(Seg3, CS).GetLocation();
		const FVector Axis = FVector::CrossProduct(P2 - P1, P3 - P2).GetSafeNormal();
		if (Axis.IsNearlyZero())
		{
			continue;
		}

		const FQuat Curl(Axis, CurlRadians);
		for (const FName& Seg : { Seg1, Seg2, Seg3 })
		{
			FTransform SegTM = ViewmodelArms->GetBoneTransformByName(Seg, CS);
			SegTM.SetRotation(Curl * SegTM.GetRotation());
			ViewmodelArms->SetBoneTransformByName(Seg, SegTM, CS);
		}
	}
}

void AFPSCharacter::ApplyViewmodelSettings()
{
	FirstPersonCamera->SetEnableFirstPersonFieldOfView(true);
	FirstPersonCamera->SetFirstPersonFieldOfView(ViewmodelFOV);
	FirstPersonCamera->SetEnableFirstPersonScale(true);
	FirstPersonCamera->SetFirstPersonScale(ViewmodelScale);
}

FVector AFPSCharacter::GetViewmodelOffset() const
{
	// CS2 axes: x = right, y = forward, z = up, relative to its defaults (1, 1, -1). Camera space: X fwd, Y right, Z up.
	constexpr float InchesToCm = 2.54f;
	return FVector(ViewmodelOffsetY - 1.f, ViewmodelOffsetX - 1.f, ViewmodelOffsetZ + 1.f) * InchesToCm;
}

void AFPSCharacter::viewmodel_fov(float Value)
{
	ViewmodelFOV = FMath::Clamp(Value, 54.f, 68.f);
	ApplyViewmodelSettings();
}

void AFPSCharacter::viewmodel_offset_x(float Value)
{
	ViewmodelOffsetX = FMath::Clamp(Value, -2.5f, 2.5f);
}

void AFPSCharacter::viewmodel_offset_y(float Value)
{
	ViewmodelOffsetY = FMath::Clamp(Value, -2.f, 2.f);
}

void AFPSCharacter::viewmodel_offset_z(float Value)
{
	ViewmodelOffsetZ = FMath::Clamp(Value, -2.f, 2.f);
}

void AFPSCharacter::GunNudge(float X, float Y, float Z, float Pitch, float Yaw, float Roll)
{
	if (!CurrentWeapon) return;
	FTransform T = CurrentWeapon->GetHandAdjustment();
	T.SetLocation(T.GetLocation() + FVector(X, Y, Z));
	T.SetRotation((T.Rotator() + FRotator(Pitch, Yaw, Roll)).Quaternion());
	CurrentWeapon->SetHandAdjustment(T);
	CurrentWeapon->AttachToHand(FirstPersonMesh, WeaponAttachSocket);
	GripPrint();
}

void AFPSCharacter::LeftNudge(float X, float Y, float Z, float Pitch, float Yaw, float Roll)
{
	if (!CurrentWeapon) return;
	if (CurrentWeapon->HasLeftHandGrip())
	{
		FTransform T = CurrentWeapon->GetLeftHandGrip();
		T.SetLocation(T.GetLocation() + FVector(X, Y, Z));
		T.SetRotation((T.Rotator() + FRotator(Pitch, Yaw, Roll)).Quaternion());
		CurrentWeapon->SetLeftHandGrip(T);
	}
	else
	{
		LeftHandIKOffset += FVector(X, Y, Z);
	}
	GripPrint();
}

void AFPSCharacter::MoveGun(float X, float Y, float Z, float Pitch, float Yaw, float Roll)
{
	if (!CurrentWeapon) return;
	CurrentWeapon->SetHandAdjustment(FTransform(FRotator(Pitch, Yaw, Roll), FVector(X, Y, Z)));
	CurrentWeapon->AttachToHand(FirstPersonMesh, WeaponAttachSocket);
	GripPrint();
}

void AFPSCharacter::GripPrint()
{
	if (!CurrentWeapon) return;
	const FTransform& H = CurrentWeapon->GetHandAdjustment();
	FString Msg = FString::Printf(TEXT("[Grip] %s HandAdjustment Loc=%s Rot=%s"), *GetNameSafe(CurrentWeapon->GetClass()),
		*H.GetLocation().ToString(), *H.Rotator().ToString());
	if (CurrentWeapon->HasLeftHandGrip())
	{
		const FTransform& L = CurrentWeapon->GetLeftHandGrip();
		Msg += FString::Printf(TEXT(" | LeftHandGrip Loc=%s Rot=%s"), *L.GetLocation().ToString(), *L.Rotator().ToString());
	}
	else
	{
		Msg += FString::Printf(TEXT(" | LeftHandIKOffset=%s"), *LeftHandIKOffset.ToString());
	}
	UE_LOG(LogTemp, Display, TEXT("%s"), *Msg);
	if (GEngine) GEngine->AddOnScreenDebugMessage(9123, 15.f, FColor::Cyan, Msg);
}

void AFPSCharacter::viewmodel_presetpos(int32 Preset)
{
	switch (Preset)
	{
	case 2: ViewmodelFOV = 54.f; ViewmodelOffsetX = 0.f; ViewmodelOffsetY = 0.f; ViewmodelOffsetZ = 0.f; break;
	case 3: ViewmodelFOV = 68.f; ViewmodelOffsetX = 2.5f; ViewmodelOffsetY = 0.f; ViewmodelOffsetZ = -1.5f; break;
	default: ViewmodelFOV = 60.f; ViewmodelOffsetX = 1.f; ViewmodelOffsetY = 1.f; ViewmodelOffsetZ = -1.f; break;
	}
	ApplyViewmodelSettings();
}

void AFPSCharacter::StartWalk()
{
	bIsWalking = true;
	UpdateMoveSpeed();
}

void AFPSCharacter::StopWalk()
{
	bIsWalking = false;
	UpdateMoveSpeed();
}

void AFPSCharacter::StartCrouch()
{
	Crouch();
}

void AFPSCharacter::StopCrouch()
{
	UnCrouch();
}

void AFPSCharacter::UpdateMoveSpeed()
{
	GetCharacterMovement()->MaxWalkSpeed = bIsWalking ? WalkSpeed : RunSpeed;
}

void AFPSCharacter::Move(const FInputActionValue& Value)
{
	const FVector2D MoveVector = Value.Get<FVector2D>();
	if (!Controller)
	{
		return;
	}

	const FRotator Rotation = Controller->GetControlRotation();
	const FRotator YawRotation(0, Rotation.Yaw, 0);

	const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
	const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

	AddMovementInput(ForwardDirection, MoveVector.Y);
	AddMovementInput(RightDirection, MoveVector.X);
}

void AFPSCharacter::Look(const FInputActionValue& Value)
{
	const FVector2D LookVector = Value.Get<FVector2D>();

	// Keep aim feel consistent when zoomed: scale by the FOV ratio.
	const float Sensitivity = FirstPersonCamera->FieldOfView / 90.f;
	AddControllerYawInput(LookVector.X * Sensitivity);
	AddControllerPitchInput(LookVector.Y * Sensitivity);
}

void AFPSCharacter::StartJump()
{
	Jump();
}

void AFPSCharacter::StopJump()
{
	StopJumping();
}

void AFPSCharacter::StartFire()
{
	if (bPlayerDead)
	{
		return;
	}
	if (CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		CurrentWeapon->SetGrenadeButton(true, true);
	}
	else if (CurrentWeapon && CurrentWeapon->IsMelee())
	{
		CurrentWeapon->SetKnifeButton(true, true);
	}
	else if (CurrentWeapon)
	{
		CurrentWeapon->StartFire();
	}
}

void AFPSCharacter::StopFire()
{
	if (CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		CurrentWeapon->SetGrenadeButton(true, false);
	}
	else if (CurrentWeapon && CurrentWeapon->IsMelee())
	{
		CurrentWeapon->SetKnifeButton(true, false);
	}
	else if (CurrentWeapon)
	{
		CurrentWeapon->StopFire();
	}
}

void AFPSCharacter::Reload()
{
	if (CurrentWeapon)
	{
		CurrentWeapon->StartReload();
	}
}

float AFPSCharacter::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (!HasAuthority() || bPlayerDead)
	{
		return 0.f;
	}
	if (AFPSGameMode::AreTeammates(EventInstigator, GetController()))
	{
		return 0.f; // No friendly fire.
	}
	float ActualDamage = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);
	UE_LOG(LogTemp, Warning, TEXT("[NET] %s took %.0f from %s, health %.0f"), *GetNameSafe(GetPlayerState()), ActualDamage,
		EventInstigator ? *GetNameSafe(EventInstigator->PlayerState) : TEXT("world"), FMath::Max(CurrentHealth - ActualDamage, 0.f));

	CurrentHealth = FMath::Clamp(CurrentHealth - ActualDamage, 0.f, MaxHealth);

	// Tell the victim they were hit, and where (head = top of the capsule, as the weapon decides it).
	if (ActualDamage > 0.f && DamageEvent.IsOfType(FPointDamageEvent::ClassID))
	{
		const FPointDamageEvent& Point = static_cast<const FPointDamageEvent&>(DamageEvent);
		const float Relative = Point.HitInfo.ImpactPoint.Z - GetActorLocation().Z;
		ClientTookHit(Relative > GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - 25.f);
	}
	if (ActualDamage > 0.f)
	{
		// Direction indicator: the shooter for bullets/knife, the grenade itself for explosions.
		const APawn* Attacker = EventInstigator ? EventInstigator->GetPawn() : nullptr;
		const bool bExplosion = DamageEvent.IsOfType(FRadialDamageEvent::ClassID);
		const AActor* Source = (bExplosion && DamageCauser) ? DamageCauser : Attacker ? static_cast<const AActor*>(Attacker) : DamageCauser;
		if (Source && Source != this)
		{
			ClientDamageFrom(Source->GetActorLocation());
		}
	}
	if (bScoped && ActualDamage > 0.f)
	{
		// Getting hit while scoped knocks the aim.
		AddViewPunch(FRotator(FMath::FRandRange(1.5f, 2.5f), FMath::FRandRange(-1.f, 1.f), 0.f));
	}

	if (CurrentHealth <= 0.f && !bPlayerDead)
	{
		bPlayerDead = true;
		if (AFPSGameMode* GM = GetWorld()->GetAuthGameMode<AFPSGameMode>())
		{
			GM->OnPlayerDied(GetController(), EventInstigator);
		}
		if (CurrentWeapon)
		{
			CurrentWeapon->StopFire();
		}
		// Push the body away from the shot (point damage), or away from the blast (grenade).
		FVector HitDirection = DamageCauser ? (GetActorLocation() - DamageCauser->GetActorLocation()).GetSafeNormal() : -GetActorForwardVector();
		if (DamageEvent.IsOfType(FPointDamageEvent::ClassID))
		{
			HitDirection = static_cast<const FPointDamageEvent&>(DamageEvent).ShotDirection.GetSafeNormal();
		}
		// Knock-back is mostly horizontal; only a little lift so it reads as a hit, not a jump.
		HitDirection.Z = FMath::Clamp(HitDirection.Z, -0.2f, 0.2f);
		DeathImpulse = (HitDirection.GetSafeNormal2D() + FVector(0.f, 0.f, 0.1f)).GetSafeNormal() * FMath::Clamp(ActualDamage * 22.f, 1500.f, 3000.f);
		GetCharacterMovement()->StopMovementImmediately();
		GetCharacterMovement()->DisableMovement();
		StartRagdoll();
	}

	return ActualDamage;
}

void AFPSCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AFPSCharacter, CurrentHealth);
	DOREPLIFETIME(AFPSCharacter, bPlayerDead);
	DOREPLIFETIME(AFPSCharacter, DeathImpulse);
	DOREPLIFETIME(AFPSCharacter, bHasHelmet);
	DOREPLIFETIME_CONDITION(AFPSCharacter, ReplicatedSlot, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AFPSCharacter, bRepGrenadePinPulled, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AFPSCharacter, RepGrenadeThrowMode, COND_SkipOwner);
}

void AFPSCharacter::NotifyControllerChanged()
{
	Super::NotifyControllerChanged();
	SetupLocalView();
}

FName AFPSCharacter::GetUpperChestBone() const
{
	// UE5 mannequin: spine_05; the older UE4 skeleton (Team B's model) tops out at spine_03.
	const USkeletalMesh* Asset = GetMesh()->GetSkeletalMeshAsset();
	return Asset && Asset->GetRefSkeleton().FindBoneIndex(TEXT("spine_05")) != INDEX_NONE ? FName(TEXT("spine_05")) : FName(TEXT("spine_03"));
}

void AFPSCharacter::TryApplyTeamLook()
{
	const AFPSPlayerState* PS = GetPlayerState<AFPSPlayerState>();
	if (!PS || PS->Team < 0)
	{
		return;
	}
	GetWorldTimerManager().ClearTimer(TimerHandle_TeamLook);
	if (bPlayerDead)
	{
		return;
	}
	USkeletalMesh* TeamMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Survivalist/Mesh/SK_Military_Survivalist.SK_Military_Survivalist"));
	if (!TeamMesh)
	{
		return;
	}
	USkeletalMeshComponent* Body = GetMesh();
	Body->SetSkeletalMesh(TeamMesh, true);
	Body->SetPhysicsAsset(TeamMesh->GetPhysicsAsset());
	// The body anim instance reloads clips converted to this skeleton (see UFPSBodyAnimInstance::LoadAnims).
	Body->SetAnimInstanceClass(nullptr);
	Body->SetAnimInstanceClass(UFPSBodyAnimInstance::StaticClass());
	if (IsLocallyControlled() && IsPlayerControlled())
	{
		Body->HideBoneByName(GetUpperChestBone(), PBO_None);
		// First-person arms: the survivalist's dedicated first-person gloved arms, with its first-person
		// sleeves following the same pose (posed from the first-person rig, see UpdateViewmodelArms).
		USkeletalMesh* ArmsMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Survivalist/FPSArms/SK_Miliary_FPS_Arms_Gloves1.SK_Miliary_FPS_Arms_Gloves1"));
		USkeletalMesh* SleevesMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Survivalist/FPSArms/SK_Miliary_Military_FPS_Shirt3.SK_Miliary_Military_FPS_Shirt3"));
		if (ArmsMesh)
		{
			ViewmodelArms->SetSkinnedAssetAndUpdate(ArmsMesh);
			// The old arms model had slots swapped for an invisible material (ViewmodelArmsHiddenSlots); those
			// overrides stay on the component and would hide these hands.
			ViewmodelArms->EmptyOverrideMaterials();
			UE_LOG(LogTemp, Warning, TEXT("[TEAM] first-person arms %s, %d material slots"), *ArmsMesh->GetName(), ViewmodelArms->GetNumMaterials());
			if (SleevesMesh && !ViewmodelSleeves)
			{
				ViewmodelSleeves = NewObject<USkeletalMeshComponent>(this, TEXT("ViewmodelSleeves"));
				ViewmodelSleeves->SetSkeletalMesh(SleevesMesh);
				ViewmodelSleeves->SetupAttachment(ViewmodelArms);
				ViewmodelSleeves->SetOnlyOwnerSee(true);
				ViewmodelSleeves->CastShadow = false;
				ViewmodelSleeves->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				ViewmodelSleeves->SetFirstPersonPrimitiveType(bThirdPerson ? EFirstPersonPrimitiveType::None : EFirstPersonPrimitiveType::FirstPerson);
				ViewmodelSleeves->RegisterComponent();
				ViewmodelSleeves->SetLeaderPoseComponent(ViewmodelArms);
			}
		}
	}
	ApplyOutfitVariants(PS->GetPlayerName());
	UpdateThirdPersonWeapon(CurrentWeapon ? GetWeaponSlot(CurrentWeapon) : ReplicatedSlot);
	UE_LOG(LogTemp, Warning, TEXT("[TEAM] %s wears %s"), *GetName(), *TeamMesh->GetName());
}

void AFPSCharacter::ApplyOutfitVariants(const FString& PlayerName)
{
	// Colour variants shipped with the survivalist (Survivalist_Textures.zip), per material slot.
	struct FOutfitPart
	{
		const TCHAR* Material;
		TArray<const TCHAR*> Textures;
	};
	static const FOutfitPart Parts[] = {
		{ TEXT("Mat_Military_Cap_1"), { TEXT("T_Military_Cap1_skin1_color"), TEXT("T_Military_Cap1_skin2_color"), TEXT("T_Military_Cap1_skin3_color"), TEXT("T_Military_Cap1_skin4_color") } },
		{ TEXT("Mat_Military_Backpack_1"), { TEXT("T_Military_Backpack1_color_skin1"), TEXT("T_Military_Backpack1_color_skin2"), TEXT("T_Military_Backpack1_color_skin3"), TEXT("T_Military_Backpack1_color_skin4") } },
		{ TEXT("Mat_Military_Vest_1"), { TEXT("T_Military_Vest1_Skin1_color"), TEXT("T_Military_Vest1_Skin2_color"), TEXT("T_Military_Vest1_Skin3_color") } },
		{ TEXT("Mat_Military_Pouches_1"), { TEXT("T_Military_Pouches1_Skin1_color"), TEXT("T_Military_Pouches1_Skin2_color"), TEXT("T_Military_Pouches1_Skin3_color") } },
		{ TEXT("Mat_Military_Shirt_3"), { TEXT("T_Military_Shirt3_Skin1_color"), TEXT("T_Military_Shirt3_Skin2_color"), TEXT("T_Military_Shirt3_Skin3_color") } },
		{ TEXT("Mat_Military_Pants_2"), { TEXT("T_Military_Pants2_color_skin1"), TEXT("T_Military_Pants2_color_skin2"), TEXT("T_Military_Pants2_color_skin3") } },
		{ TEXT("Mat_Military_Boots_3"), { TEXT("T_Military_Boots3_Skin1_color"), TEXT("T_Military_Boots3_Skin2_color"), TEXT("T_Military_Boots3_Skin3_color") } },
		{ TEXT("Mat_Military_Gloves_1"), { TEXT("T_Military_Gloves1_color_skin1"), TEXT("T_Military_Gloves1_color_skin2") } },
	};
	// Seeded by the player's name (replicated), so every machine dresses the same player the same way.
	FRandomStream Stream(int32(GetTypeHash(PlayerName)));
	USkeletalMeshComponent* Body = GetMesh();
	TArray<FString> Picked;
	for (const FOutfitPart& Part : Parts)
	{
		const int32 Choice = Stream.RandRange(0, Part.Textures.Num() - 1);
		const int32 Slot = Body->GetMaterials().IndexOfByPredicate([&](const UMaterialInterface* M) { return M && M->GetName() == Part.Material; });
		const FString TexPath = FString::Printf(TEXT("/Game/Characters/Survivalist/Textures/%s.%s"), Part.Textures[Choice], Part.Textures[Choice]);
		UTexture* Tex = LoadObject<UTexture>(nullptr, *TexPath);
		if (Slot == INDEX_NONE || !Tex)
		{
			continue;
		}
		if (UMaterialInstanceDynamic* MID = Body->CreateDynamicMaterialInstance(Slot))
		{
			MID->SetTextureParameterValue(TEXT("DiffuseColorMap"), Tex);
			Picked.Add(FString::Printf(TEXT("%s=%d"), Part.Material + 13, Choice + 1));
		}
		// Your own first-person sleeves and gloves match your body.
		for (UMeshComponent* Viewmodel : { (UMeshComponent*)ViewmodelArms.Get(), (UMeshComponent*)ViewmodelSleeves.Get() })
		{
			if (!Viewmodel || !IsLocallyControlled())
			{
				continue;
			}
			const TArray<UMaterialInterface*> Mats = Viewmodel->GetMaterials();
			for (int32 i = 0; i < Mats.Num(); ++i)
			{
				// Match by the asset name (a dynamic instance made earlier keeps its parent's name as a prefix).
				if (Mats[i] && Mats[i]->GetName().StartsWith(Part.Material))
				{
					if (UMaterialInstanceDynamic* ArmMID = Viewmodel->CreateDynamicMaterialInstance(i))
					{
						ArmMID->SetTextureParameterValue(TEXT("DiffuseColorMap"), Tex);
					}
				}
			}
		}
	}
	UE_LOG(LogTemp, Warning, TEXT("[TEAM] %s outfit %s"), *PlayerName, *FString::Join(Picked, TEXT(" ")));
}

void AFPSCharacter::SetupLocalView()
{
	// Runs once this character is controlled on this machine (on a client that can be after BeginPlay).
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (bLocalViewApplied || !PC || !PC->IsLocalController())
	{
		return;
	}
	bLocalViewApplied = true;
	if (GetMesh()->GetSkeletalMeshAsset())
	{
		// spine_05 = upper chest: hides shoulders, arms, neck and head, leaving the lower torso and legs.
		GetMesh()->HideBoneByName(GetUpperChestBone(), PBO_None);
	}
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
	{
		if (DefaultMappingContext)
		{
			Subsystem->AddMappingContext(DefaultMappingContext, 0);
		}
	}
}

void AFPSCharacter::UpdateThirdPersonWeapon(int32 InSlot)
{
	const AFPSWeapon* Weapon = Weapons.IsValidIndex(InSlot) ? Weapons[InSlot].Get() : nullptr;
	UStaticMeshComponent* Source = Weapon ? Weapon->GetDisplayMeshComponent() : nullptr;

	// Remove the previous gun's extra parts.
	for (UStaticMeshComponent* Part : ThirdPersonParts)
	{
		if (Part)
		{
			Part->DestroyComponent();
		}
	}
	ThirdPersonParts.Reset();

	// Some guns are built from several parts attached under the display mesh (which may itself be empty).
	TArray<USceneComponent*> SourceChildren;
	if (Source)
	{
		Source->GetChildrenComponents(true, SourceChildren);
	}
	TArray<UStaticMeshComponent*> SourceParts;
	for (USceneComponent* Child : SourceChildren)
	{
		UStaticMeshComponent* SM = Cast<UStaticMeshComponent>(Child);
		if (SM && SM->GetStaticMesh() && SM->GetOwner() == Weapon)
		{
			SourceParts.Add(SM);
		}
	}
	if (!Source || (!Source->GetStaticMesh() && SourceParts.Num() == 0))
	{
		UE_LOG(LogTemp, Warning, TEXT("[TPGUN] %s slot %d: no display mesh (weapon=%s)"), *GetName(), InSlot, *GetNameSafe(Weapon));
		ThirdPersonWeapon->SetStaticMesh(nullptr);
		return;
	}
	// Same grip as the first-person gun: copy its placement relative to the right hand.
	static const FName Hand(TEXT("hand_r"));
	const FTransform GunInHand = Source->GetComponentTransform().GetRelativeTransform(FirstPersonMesh->GetSocketTransform(Hand));
	ThirdPersonWeapon->SetStaticMesh(Source->GetStaticMesh());
	ThirdPersonWeapon->SetHiddenInGame(false);
	const FName GrenadeSocket = Weapon->IsThrowable() ? Weapon->GetGrenadeData()->ThirdPersonHandSocket
		: Weapon->IsMelee() ? Weapon->GetKnifeData()->ThirdPersonHandSocket : NAME_None;
	if (!GrenadeSocket.IsNone() && GetMesh()->DoesSocketExist(GrenadeSocket))
	{
		// A dedicated grenade socket on the body places it exactly; no copy of the first-person grip needed.
		ThirdPersonWeapon->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, GrenadeSocket);
		ThirdPersonWeapon->SetRelativeTransform(FTransform::Identity);
	}
	else
	{
		if (ThirdPersonWeapon->GetAttachSocketName() != Hand)
		{
			ThirdPersonWeapon->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, Hand);
		}
		ThirdPersonWeapon->SetRelativeTransform(GunInHand);
	}
	for (UStaticMeshComponent* SourcePart : SourceParts)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this);
		Part->SetStaticMesh(SourcePart->GetStaticMesh());
		for (int32 i = 0; i < SourcePart->GetNumMaterials(); ++i)
		{
			Part->SetMaterial(i, SourcePart->GetMaterial(i));
		}
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetOwnerNoSee(true);
		Part->SetupAttachment(ThirdPersonWeapon);
		Part->SetRelativeTransform(SourcePart->GetComponentTransform().GetRelativeTransform(Source->GetComponentTransform()));
		Part->RegisterComponent();
		ThirdPersonParts.Add(Part);
	}
	// Muzzle flash: same place on the gun as the first-person one.
	if (!ThirdPersonMuzzle)
	{
		ThirdPersonMuzzle = NewObject<UStaticMeshComponent>(this);
		ThirdPersonMuzzle->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ThirdPersonMuzzle->SetOwnerNoSee(true);
		ThirdPersonMuzzle->CastShadow = false;
		ThirdPersonMuzzle->SetupAttachment(ThirdPersonWeapon);
		ThirdPersonMuzzle->RegisterComponent();
	}
	ThirdPersonMuzzle->SetHiddenInGame(true);
	UStaticMeshComponent* SourceFlash = Weapon->GetMuzzleFlashComponent();
	if (SourceFlash && SourceFlash->GetStaticMesh() && !Weapon->IsMelee() && !Weapon->IsThrowable())
	{
		ThirdPersonMuzzle->SetStaticMesh(SourceFlash->GetStaticMesh());
		ThirdPersonMuzzle->SetMaterial(0, SourceFlash->GetMaterial(0));
		ThirdPersonMuzzle->SetRelativeTransform(SourceFlash->GetComponentTransform().GetRelativeTransform(Source->GetComponentTransform()));
	}
	else
	{
		ThirdPersonMuzzle->SetStaticMesh(nullptr);
	}
	for (int32 i = 0; Source->GetStaticMesh() && i < Source->GetNumMaterials(); ++i)
	{
		ThirdPersonWeapon->SetMaterial(i, Source->GetMaterial(i));
	}
	UE_LOG(LogTemp, Warning, TEXT("[TPGUN] %s slot %d mesh=%s parts=%d rel=%s attachedTo=%s socket=%s world=%s hand=%s visible=%d hiddenInGame=%d"),
		*GetName(), InSlot, *GetNameSafe(Source->GetStaticMesh()), SourceParts.Num(), *GunInHand.ToString(),
		*GetNameSafe(ThirdPersonWeapon->GetAttachParent()), *ThirdPersonWeapon->GetAttachSocketName().ToString(),
		*ThirdPersonWeapon->GetComponentLocation().ToString(), *GetMesh()->GetSocketLocation(Hand).ToString(),
		ThirdPersonWeapon->IsVisible(), ThirdPersonWeapon->bHiddenInGame);
}

void AFPSCharacter::OnRep_ReplicatedSlot()
{
	UpdateThirdPersonWeapon(ReplicatedSlot);
}

void AFPSCharacter::OnRep_Health(float OldHealth)
{
	if (bScoped && CurrentHealth < OldHealth)
	{
		AddViewPunch(FRotator(FMath::FRandRange(1.5f, 2.5f), FMath::FRandRange(-1.f, 1.f), 0.f));
	}
}

void AFPSCharacter::OnRep_PlayerDead()
{
	if (bPlayerDead)
	{
		GetCharacterMovement()->DisableMovement();
		StartRagdoll();
	}
}

void AFPSCharacter::StartRagdoll()
{
	if (bRagdolled)
	{
		return;
	}
	bRagdolled = true;

	// Death cry, heard by everyone nearby (and the dying player).
	if (USoundBase* DeathSound = LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/Player/Death_Ouch.Death_Ouch")))
	{
		UGameplayStatics::PlaySoundAtLocation(this, DeathSound, GetActorLocation(), FRotator::ZeroRotator, 1.f, FMath::FRandRange(0.95f, 1.05f), 0.f, FPSGetAttenuation(300.f, 2500.f));
	}
	SetScoped(false);
	for (AFPSWeapon* Weapon : Weapons)
	{
		if (Weapon && Weapon->IsThrowable())
		{
			// Death cancels any pin pull / throw in progress, on every machine (no late projectile, no stuck state).
			Weapon->CancelGrenade();
		}
		if (Weapon && Weapon->IsMelee())
		{
			Weapon->CancelKnife(); // No hit lands after death.
		}
	}
	GetWorldTimerManager().ClearTimer(TimerHandle_TPGrenadeRelease);
	GetWorldTimerManager().ClearTimer(TimerHandle_TPGrenadeShow);
	GetWorldTimerManager().ClearTimer(TimerHandle_KnifeStabHit);
	bRepGrenadePinPulled = false;
	if (CurrentWeapon)
	{
		CurrentWeapon->StopFire();
		CurrentWeapon->SetEquipped(false);
	}
	ViewmodelArms->SetVisibility(false, true);
	GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	USkeletalMeshComponent* Body = GetMesh();
	// The owner's body had its upper half hidden for the first-person view; show it all now.
	Body->UnHideBoneByName(GetUpperChestBone());
	Body->SetVisibility(true, false);
	Body->SetOwnerNoSee(false);

	// A death clip picked from the hit direction plays first; physics takes over near its end, so the body
	// still settles against whatever is around it.
	float DeathClipLength = 0.f;
	if (UFPSBodyAnimInstance* BodyAnim = Cast<UFPSBodyAnimInstance>(Body->GetAnimInstance()))
	{
		DeathClipLength = BodyAnim->PlayDeath(FVector(DeathImpulse), bIsCrouched);
	}
	bDeathClipPlayed = DeathClipLength > 0.f;
	if (bDeathClipPlayed)
	{
		GetWorldTimerManager().SetTimer(TimerHandle_DeathRagdoll, this, &AFPSCharacter::StartRagdollPhysics, DeathClipLength * 0.7f, false);
	}
	else
	{
		StartRagdollPhysics();
	}

	// Drop the gun.
	if (ThirdPersonWeapon->GetStaticMesh())
	{
		ThirdPersonWeapon->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		ThirdPersonWeapon->SetOwnerNoSee(false);
		ThirdPersonWeapon->SetCollisionProfileName(TEXT("PhysicsActor"));
		ThirdPersonWeapon->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		ThirdPersonWeapon->SetSimulatePhysics(true);
		ThirdPersonWeapon->AddImpulse(FVector(DeathImpulse) * 0.3f, NAME_None, true);
	}

	// The dying player watches their body from a step back.
	if (IsLocallyControlled())
	{
		FirstPersonCamera->SetActive(false);
		ThirdPersonCamera->SetActive(true);
	}
}

void AFPSCharacter::StartRagdollPhysics()
{
	USkeletalMeshComponent* Body = GetMesh();
	const bool bAfterClip = bDeathClipPlayed;
	if (!Body->GetPhysicsAsset())
	{
		Body->SetPhysicsAsset(LoadObject<UPhysicsAsset>(nullptr, TEXT("/Game/Mercenary_Male_WaveforceStudio/Rig/PA_MER_ME.PA_MER_ME")));
	}
	Body->SetCollisionProfileName(TEXT("Ragdoll"));
	// Fast-moving ragdoll: sweep so it hits walls instead of passing through.
	Body->SetAllUseCCD(true);
	Body->SetAllBodiesSimulatePhysics(true);
	Body->SetSimulatePhysics(true);
	Body->WakeAllRigidBodies();
	Body->bBlendPhysics = true;
	// Every bone gets the same velocity change, so the whole body is thrown along the killing shot.
	// Whole body gets a light push; chest and head get the full blow, so the upper body is slammed back
	// and the legs trail behind (falls over backwards instead of hopping).
	// After a death clip the body is already falling, so only a light push; without one, the full blow.
	const float Push = bAfterClip ? 0.25f : 1.f;
	Body->AddImpulseToAllBodiesBelow(FVector(DeathImpulse) * 0.3f * Push, NAME_None, true, true);
	Body->AddImpulseToAllBodiesBelow(FVector(DeathImpulse) * 0.8f * Push, TEXT("spine_03"), true, true);
	UE_LOG(LogTemp, Warning, TEXT("[DEATH] %s ragdoll physicsAsset=%s impulse=%s push=%.2f"), *GetName(), *GetNameSafe(Body->GetPhysicsAsset()), *FVector(DeathImpulse).ToString(), Push);
}

void AFPSCharacter::NotifyHitMarker(bool bHeadshot)
{
	if (IsLocallyControlled())
	{
		ShowHitMarker(bHeadshot);
	}
	else
	{
		ClientHitMarker(bHeadshot);
	}
}

void AFPSCharacter::ServerReloadFX_Implementation()
{
	MulticastReloadFX();
}

void AFPSCharacter::MulticastReloadFX_Implementation()
{
	BodyReloadTime = GetWorld()->GetTimeSeconds();
	FPSNoise::Report(this, GetActorLocation(), 0.15f, FPSNoise::Reload);
	// The reloading player already hears their own reload.
	const AFPSWeapon* Weapon = Weapons.IsValidIndex(ReplicatedSlot) ? Weapons[ReplicatedSlot].Get() : nullptr;
	if (!FPSIsLocalHuman(this) && Weapon && Weapon->GetReloadSound())
	{
		UGameplayStatics::PlaySoundAtLocation(this, Weapon->GetReloadSound(), GetActorLocation(), FRotator::ZeroRotator, 1.f, 1.f, 0.f, FPSGetAttenuation(150.f, 1200.f));
	}
}

void AFPSCharacter::Helmet()
{
	const bool bOn = !bHasHelmet;
	bHasHelmet = bOn;
	if (!HasAuthority())
	{
		ServerSetHelmet(bOn);
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 3.f, FColor::Yellow, bOn ? TEXT("Helmet on") : TEXT("Helmet off"));
	}
}

void AFPSCharacter::ServerSetHelmet_Implementation(bool bOn)
{
	bHasHelmet = bOn;
}

void AFPSCharacter::ClientTookHit_Implementation(bool bHeadshot)
{
	USoundBase* Sound = nullptr;
	if (bHeadshot)
	{
		Sound = bHasHelmet
			? LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/Player/Hit_Head.Hit_Head"), nullptr, LOAD_NoWarn | LOAD_Quiet)
			: LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/Player/Hit_Headshot.Hit_Headshot"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	if (!Sound)
	{
		Sound = LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/Player/Hit_Body.Hit_Body"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	if (Sound)
	{
		FPSPlayOwnerSound2D(this, Sound, 1.f, FMath::FRandRange(0.95f, 1.05f));
	}
}

void AFPSCharacter::ClientHitMarker_Implementation(bool bHeadshot)
{
	ShowHitMarker(bHeadshot);
}

void AFPSCharacter::ServerEquipSlot_Implementation(int32 InSlot)
{
	if (Weapons.IsValidIndex(InSlot))
	{
		for (int32 i = 0; i < Weapons.Num(); ++i)
		{
			if (i != InSlot && Weapons[i] && Weapons[i]->IsMelee())
			{
				Weapons[i]->ServerCancelKnife();
			}
		}
		ReplicatedSlot = InSlot;
		UpdateThirdPersonWeapon(InSlot);
	}
}

void AFPSCharacter::ServerFireShots_Implementation(int32 InSlot, FVector EyeLocation, const TArray<FVector>& Directions)
{
	if (!Weapons.IsValidIndex(InSlot) || bPlayerDead || Directions.Num() > 16)
	{
		return;
	}
	const TArray<FVector> Impacts = Weapons[InSlot]->ServerFire(EyeLocation, Directions, GetController());
	MulticastShotFX(InSlot, Impacts);
}

int32 AFPSCharacter::GetHeldKind() const
{
	const int32 Slot = IsLocallyControlled() ? GetWeaponSlot(CurrentWeapon) : ReplicatedSlot;
	const AFPSWeapon* Weapon = Weapons.IsValidIndex(Slot) ? Weapons[Slot].Get() : CurrentWeapon.Get();
	if (!Weapon)
	{
		return 0;
	}
	return Weapon->IsMelee() ? 1 : (Weapon->IsThrowable() ? 2 : 0);
}

void AFPSCharacter::MulticastActionFX_Implementation(bool bThrow)
{
	(bThrow ? BodyThrowTime : BodyMeleeTime) = GetWorld()->GetTimeSeconds();
}

void AFPSCharacter::MulticastShotFX_Implementation(int32 InSlot, const TArray<FVector>& Impacts)
{
	BodyFireTime = GetWorld()->GetTimeSeconds();
	if (HasAuthority() && Weapons.IsValidIndex(InSlot) && !Weapons[InSlot]->IsMelee())
	{
		FPSNoise::Report(this, GetActorLocation(), 1.f, FPSNoise::Gunshot);
	}
	if (ThirdPersonMuzzle && ThirdPersonMuzzle->GetStaticMesh() && !FPSIsLocalHuman(this))
	{
		ThirdPersonMuzzle->SetRelativeRotation(ThirdPersonMuzzle->GetRelativeRotation() + FRotator(0.f, 0.f, FMath::FRandRange(40.f, 140.f)));
		ThirdPersonMuzzle->SetHiddenInGame(false);
		GetWorldTimerManager().SetTimer(TimerHandle_ThirdPersonMuzzle, FTimerDelegate::CreateWeakLambda(this, [this]() { if (ThirdPersonMuzzle) { ThirdPersonMuzzle->SetHiddenInGame(true); } }), 0.05f, false);
	}
	// The shooter already drew their own shot (a bot draws nothing itself, so the host shows it here).
	if (FPSIsLocalHuman(this) || !Weapons.IsValidIndex(InSlot))
	{
		return;
	}
	// Tracers start at the gun in this player's hands (seen by others), or around the chest if it has no muzzle.
	const FVector Muzzle = (ThirdPersonMuzzle && ThirdPersonMuzzle->GetStaticMesh()) ? ThirdPersonMuzzle->GetComponentLocation()
		: (ThirdPersonWeapon ? ThirdPersonWeapon->GetComponentLocation() : GetActorLocation() + FVector(0.f, 0.f, 50.f));
	// The host's server trace already left bullet holes; it still draws tracers and blood.
	Weapons[InSlot]->PlayRemoteShotFX(GetActorLocation() + FVector(0.f, 0.f, 60.f), Muzzle, Impacts, !HasAuthority());
}

void AFPSCharacter::Host()
{
	UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this)), true, TEXT("listen"));
}

void AFPSCharacter::Join(const FString& Address)
{
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->ClientTravel(Address, TRAVEL_Absolute);
	}
}

static UFPSBackendSubsystem* GetBackend(const AActor* Actor)
{
	const UGameInstance* GI = Actor ? Actor->GetGameInstance() : nullptr;
	return GI ? GI->GetSubsystem<UFPSBackendSubsystem>() : nullptr;
}

void AFPSCharacter::Servers()
{
	if (UFPSBackendSubsystem* Backend = GetBackend(this)) { Backend->RefreshServers(); }
}

void AFPSCharacter::JoinServer(int32 Number)
{
	if (UFPSBackendSubsystem* Backend = GetBackend(this)) { Backend->JoinServer(Number); }
}

void AFPSCharacter::FindMatch()
{
	if (UFPSBackendSubsystem* Backend = GetBackend(this))
	{
		Backend->FindMatch(GetPlayerState() ? GetPlayerState()->GetPlayerName() : FString(FPlatformProcess::ComputerName()));
	}
}

void AFPSCharacter::CancelMatch()
{
	if (UFPSBackendSubsystem* Backend = GetBackend(this)) { Backend->CancelMatch(); }
}

void AFPSCharacter::ClientDamageFrom_Implementation(FVector_NetQuantize SourceLocation)
{
	const float Now = GetWorld()->GetTimeSeconds();
	DamageIndicators.RemoveAll([Now](const FDamageIndicator& D) { return Now - D.Time > DamageIndicatorDuration; });
	DamageIndicators.Add({ SourceLocation, Now });
}
