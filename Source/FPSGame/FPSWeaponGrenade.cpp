// Grenade half of AFPSWeapon: equip/pin-pull/hold/throw state machine (owner), server-authoritative release.
#include "FPSWeapon.h"
#include "FPSCharacter.h"
#include "FPSGrenade.h"
#include "FPSGrenadeData.h"
#include "FPSGrenadeNotifies.h"
#include "Animation/AnimMontage.h"
#include "Components/StaticMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "TimerManager.h"

namespace
{
	float MontageLength(const UAnimMontage* Montage, float Fallback)
	{
		return Montage ? Montage->GetPlayLength() / FMath::Max(Montage->RateScale, 0.01f) : Fallback;
	}

	float NotifyTime(const UAnimMontage* Montage, TSubclassOf<UAnimNotify_GrenadeBase> Class, float Fallback)
	{
		const float Time = UAnimNotify_GrenadeBase::FindNotifyTime(Montage, Class);
		return Time >= 0.f ? Time / FMath::Max(Montage->RateScale, 0.01f) : Fallback;
	}

	float PowerOf(EGrenadeThrowMode Mode)
	{
		return Mode == EGrenadeThrowMode::Strong ? 1.f : Mode == EGrenadeThrowMode::Medium ? 0.5f : 0.f;
	}
}

const UFPSGrenadeData* AFPSWeapon::GetGrenadeData() const
{
	return GrenadeData ? GrenadeData.Get() : GetDefault<UFPSGrenadeData>();
}

int32 AFPSWeapon::GetGrenadeMaxCount() const
{
	return GetGrenadeData()->MaxCount;
}

float AFPSWeapon::GetReleaseDelay(EGrenadeThrowMode Mode, bool bFirstPerson) const
{
	const UFPSGrenadeData* D = GetGrenadeData();
	const UAnimMontage* M = (bFirstPerson ? D->FirstPerson : D->ThirdPerson).GetThrow(Mode);
	return NotifyTime(M, UAnimNotify_Release::StaticClass(), D->GetTuning(Mode).ReleaseTime);
}

float AFPSWeapon::GetRecoverDelay(EGrenadeThrowMode Mode, bool bFirstPerson) const
{
	const UFPSGrenadeData* D = GetGrenadeData();
	const UAnimMontage* M = (bFirstPerson ? D->FirstPerson : D->ThirdPerson).GetThrow(Mode);
	return FMath::Max(NotifyTime(M, UAnimNotify_Recover::StaticClass(), D->GetTuning(Mode).RecoverTime), GetReleaseDelay(Mode, bFirstPerson));
}

float AFPSWeapon::GetThrowDuration(EGrenadeThrowMode Mode, bool bFirstPerson) const
{
	const UFPSGrenadeData* D = GetGrenadeData();
	const UAnimMontage* M = (bFirstPerson ? D->FirstPerson : D->ThirdPerson).GetThrow(Mode);
	return FMath::Max(MontageLength(M, D->GetTuning(Mode).TotalTime), GetRecoverDelay(Mode, bFirstPerson));
}

float AFPSWeapon::GetGrenadeStateDuration() const
{
	const UFPSGrenadeData* D = GetGrenadeData();
	switch (GrenadeState)
	{
	case EGrenadeState::Draw: return MontageLength(D->FirstPerson.Draw, D->DrawTime);
	case EGrenadeState::PinPull: return MontageLength(D->FirstPerson.PinPull, D->PinPullTime);
	case EGrenadeState::Throwing: return GetReleaseDelay(ThrowMode, true);
	case EGrenadeState::Release: return GetRecoverDelay(ThrowMode, true) - GetReleaseDelay(ThrowMode, true);
	case EGrenadeState::Recover: return GetThrowDuration(ThrowMode, true) - GetRecoverDelay(ThrowMode, true);
	default: return 0.12f;
	}
}

float AFPSWeapon::GetGrenadeStateAlpha() const
{
	return FMath::Clamp(GrenadeStateTime / FMath::Max(GetGrenadeStateDuration(), 0.01f), 0.f, 1.f);
}

void AFPSWeapon::SetGrenadeState(EGrenadeState NewState)
{
	GrenadeState = NewState;
	GrenadeStateTime = 0.f;
	UE_LOG(LogTemp, Log, TEXT("[GRENADE] %s state %s mode %s t=%.3f"), *GetName(), *UEnum::GetValueAsString(NewState),
		*UEnum::GetValueAsString(ThrowMode), GetWorld()->TimeSeconds);
}

void AFPSWeapon::ResetGrenadeFlags()
{
	bPinEventDone = bPinPulled;
	bReleaseEventDone = false;
	bRecoverEventDone = false;
	bThrowQueued = false;
	bPrimaryHeld = bSecondaryHeld = false;
	LastBothHeldTime = -100.f;
}

void AFPSWeapon::SetPinVisible(bool bVisible)
{
	if (PinComponent)
	{
		PinComponent->SetVisibility(bVisible);
	}
}

void AFPSWeapon::OnGrenadeEquipped()
{
	const UFPSGrenadeData* D = GetGrenadeData();
	if (GrenadeCount < 0) { GrenadeCount = D->MaxCount; }
	if (ServerGrenadeCount < 0) { ServerGrenadeCount = D->MaxCount; }
	if (!PinComponent && PinMesh)
	{
		PinComponent = NewObject<UStaticMeshComponent>(this);
		PinComponent->SetStaticMesh(PinMesh);
		PinComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		PinComponent->SetOnlyOwnerSee(true);
		PinComponent->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
		PinComponent->SetupAttachment(GetDisplayMeshComponent(), PinSocket);
		PinComponent->RegisterComponent();
	}
	ResetGrenadeFlags();
	CurrentAmmo = GrenadeCount;
	OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo);
	SetModelHidden(GrenadeCount <= 0);
	SetPinVisible(!bPinPulled);
	SetGrenadeState(EGrenadeState::Draw);
	if (AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner()))
	{
		Char->OnGrenadeDraw(this);
	}
}

void AFPSWeapon::CancelGrenadeOnSwitch()
{
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	const bool bLocal = Char && Char->IsLocallyControlled();
	const UFPSGrenadeData* D = GetGrenadeData();
	const bool bPinOut = GrenadeState == EGrenadeState::PinPull || GrenadeState == EGrenadeState::Holding;
	if (bLocal && GrenadeState == EGrenadeState::Throwing && !bReleaseEventDone)
	{
		// Switched mid-swing before the release frame: the throw is called off, the grenade is kept.
		Char->OnGrenadeCancelled(this, false);
	}
	else if (bLocal && bPinOut && bPinPulled)
	{
		switch (D->SwitchBehavior)
		{
		case EGrenadeSwitchBehavior::DropLive:
			Char->OnGrenadeCancelled(this, true);
			if (!D->bInfiniteSupply) { GrenadeCount = FMath::Max(GrenadeCount - 1, 0); }
			bPinPulled = false;
			break;
		case EGrenadeSwitchBehavior::ReinsertPin:
			bPinPulled = false;
			break;
		case EGrenadeSwitchBehavior::KeepPinPulled:
			break;
		}
	}
	if (GrenadeState != EGrenadeState::PinPull && GrenadeState != EGrenadeState::Holding && GrenadeState != EGrenadeState::Draw && GrenadeState != EGrenadeState::Idle)
	{
		bPinPulled = false; // A thrown (or called-off) grenade has no pin state to keep.
	}
	ResetGrenadeFlags();
	SetGrenadeState(EGrenadeState::Draw);
}

void AFPSWeapon::CancelGrenade()
{
	ServerCancelThrow();
	bPinPulled = false;
	ResetGrenadeFlags();
	SetModelHidden(false);
	SetPinVisible(true);
	SetGrenadeState(EGrenadeState::Draw);
}

void AFPSWeapon::SetGrenadeButton(bool bPrimary, bool bPressed)
{
	(bPrimary ? bPrimaryHeld : bSecondaryHeld) = bPressed;
	if (bPrimaryHeld && bSecondaryHeld)
	{
		LastBothHeldTime = GetWorld()->TimeSeconds;
	}
}

EGrenadeThrowMode AFPSWeapon::ModeFromButtons() const
{
	if (bPrimaryHeld && bSecondaryHeld)
	{
		return EGrenadeThrowMode::Medium;
	}
	return bSecondaryHeld ? EGrenadeThrowMode::Soft : EGrenadeThrowMode::Strong;
}

void AFPSWeapon::TickGrenade(float DeltaSeconds)
{
	const UFPSGrenadeData* D = GetGrenadeData();
	const AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char || !Char->IsLocallyControlled())
	{
		return; // Only the owner runs the state machine; the server acts on its RPCs.
	}
	if (bGrenadeDebug)
	{
		DrawGrenadeDebug();
	}
	if (DebugFreezeState == (int32)GrenadeState)
	{
		GrenadeStateTime = FMath::Min(GrenadeStateTime + DeltaSeconds, GetGrenadeStateDuration() * 0.4f);
		return;
	}

	const float Now = GetWorld()->TimeSeconds;
	const bool bAnyHeld = bPrimaryHeld || bSecondaryHeld;
	GrenadeStateTime += DeltaSeconds;
	if ((GrenadeState == EGrenadeState::PinPull || GrenadeState == EGrenadeState::Holding) && bAnyHeld)
	{
		// Pressing the other button while holding switches the throw to the matching mode.
		ThrowMode = ModeFromButtons();
	}
	CurrentPower = FMath::FInterpTo(CurrentPower, PowerOf(ThrowMode), DeltaSeconds, 12.f);

	switch (GrenadeState)
	{
	case EGrenadeState::Draw:
		if (GrenadeStateTime >= GetGrenadeStateDuration())
		{
			// A grenade kept pin-pulled across a weapon switch is held again straight away.
			SetGrenadeState(bPinPulled ? EGrenadeState::Holding : EGrenadeState::Idle);
		}
		break;
	case EGrenadeState::Idle:
		if (bAnyHeld && GrenadeCount > 0)
		{
			StartPinPull();
		}
		break;
	case EGrenadeState::PinPull:
	{
		bThrowQueued |= !bAnyHeld;
		const float PinOut = NotifyTime(D->FirstPerson.PinPull, UAnimNotify_PinPulled::StaticClass(), D->PinPullTime * D->PinOutFraction);
		if (!bPinEventDone && GrenadeStateTime >= PinOut)
		{
			OnPinPulledEvent();
		}
		if (GrenadeStateTime >= GetGrenadeStateDuration())
		{
			OnPinPulledEvent();
			SetGrenadeState(EGrenadeState::Holding);
			if (bThrowQueued)
			{
				StartThrow();
			}
		}
		break;
	}
	case EGrenadeState::Holding:
		// Waits with the spoon held; the throw happens when the buttons are let go (never on press).
		if (bAnyHeld)
		{
			bThrowQueued = true;
		}
		else if (bThrowQueued)
		{
			StartThrow();
		}
		break;
	case EGrenadeState::Throwing:
		if (GrenadeStateTime >= GetGrenadeStateDuration()) { OnReleaseEvent(); }
		break;
	case EGrenadeState::Release:
		if (GrenadeStateTime >= GetGrenadeStateDuration()) { OnRecoverEvent(); }
		break;
	case EGrenadeState::Recover:
		if (GrenadeStateTime >= GetGrenadeStateDuration()) { FinishThrow(); }
		break;
	}
}

void AFPSWeapon::StartPinPull()
{
	ThrowMode = ModeFromButtons();
	CurrentPower = PowerOf(ThrowMode);
	bPinPulled = false;
	ResetGrenadeFlags();
	bPrimaryHeld = ThrowMode != EGrenadeThrowMode::Soft;
	bSecondaryHeld = ThrowMode != EGrenadeThrowMode::Strong;
	SetGrenadeState(EGrenadeState::PinPull);
	if (AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner()))
	{
		Char->OnGrenadePinPullStarted(this);
	}
}

void AFPSWeapon::OnPinPulledEvent()
{
	if (bPinEventDone)
	{
		return;
	}
	bPinEventDone = true;
	bPinPulled = true;
	SetPinVisible(false);
	if (USoundBase* Sound = GetGrenadeData()->PinPullSound)
	{
		UGameplayStatics::PlaySound2D(this, Sound);
	}
}

void AFPSWeapon::StartThrow()
{
	const UFPSGrenadeData* D = GetGrenadeData();
	if (GetWorld()->TimeSeconds - LastBothHeldTime <= D->MediumReleaseGrace)
	{
		ThrowMode = EGrenadeThrowMode::Medium; // Both buttons let go together.
	}
	OnPinPulledEvent();
	bReleaseEventDone = bRecoverEventDone = false;
	bThrowQueued = false;
	SetGrenadeState(EGrenadeState::Throwing);
	if (USoundBase* Sound = D->SpoonSound)
	{
		UGameplayStatics::PlaySound2D(this, Sound);
	}
	if (AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner()))
	{
		Char->OnGrenadeThrowStarted(this, ThrowMode);
	}
}

void AFPSWeapon::HandleFirstPersonNotify(EGrenadeNotify Notify)
{
	switch (Notify)
	{
	case EGrenadeNotify::PinPulled:
		if (GrenadeState == EGrenadeState::PinPull) { OnPinPulledEvent(); }
		break;
	case EGrenadeNotify::Release:
		if (GrenadeState == EGrenadeState::Throwing) { OnReleaseEvent(); }
		break;
	case EGrenadeNotify::Recover:
		if (GrenadeState == EGrenadeState::Release) { OnRecoverEvent(); }
		break;
	default:
		break;
	}
}

void AFPSWeapon::OnReleaseEvent()
{
	if (bReleaseEventDone)
	{
		return;
	}
	bReleaseEventDone = true;
	const UFPSGrenadeData* D = GetGrenadeData();
	// The held grenade leaves the hand; the real projectile is spawned by the server at its release frame.
	SetModelHidden(true);
	bPinPulled = false;
	if (!D->bInfiniteSupply)
	{
		GrenadeCount = FMath::Max(GrenadeCount - 1, 0);
	}
	CurrentAmmo = GrenadeCount;
	OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo);
	LastFireTime = GetWorld()->TimeSeconds;
	if (USoundBase* Sound = D->ThrowSound)
	{
		UGameplayStatics::PlaySound2D(this, Sound);
	}
	if (AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner()))
	{
		Char->AddViewPunch(D->ReleaseCameraTilt);
	}
	SetGrenadeState(EGrenadeState::Release);
}

void AFPSWeapon::OnRecoverEvent()
{
	OnReleaseEvent();
	if (bRecoverEventDone)
	{
		return;
	}
	bRecoverEventDone = true;
	SetGrenadeState(EGrenadeState::Recover);
}

void AFPSWeapon::FinishThrow()
{
	const UFPSGrenadeData* D = GetGrenadeData();
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (GrenadeCount <= 0)
	{
		SetGrenadeState(EGrenadeState::Idle);
		if (Char && D->bSwitchAwayWhenEmpty)
		{
			Char->SwitchToLastWeapon();
		}
		return;
	}
	// Next grenade from the pouch.
	SetModelHidden(false);
	SetPinVisible(true);
	ResetGrenadeFlags();
	SetGrenadeState(EGrenadeState::Draw);
	if (Char)
	{
		Char->OnGrenadeDraw(this);
	}
}

void AFPSWeapon::ComputeThrow(EGrenadeThrowMode Mode, FVector& OutLocation, FVector& OutVelocity) const
{
	const AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char)
	{
		OutLocation = GetActorLocation();
		OutVelocity = FVector::ZeroVector;
		return;
	}
	const UFPSGrenadeData* D = GetGrenadeData();
	const FGrenadeThrowTuning& Tuning = D->GetTuning(Mode);

	FVector EyeLocation;
	FRotator ViewRotation;
	Char->GetThrowViewPoint(EyeLocation, ViewRotation);
	// Camera forward, bent upward: more when looking down, none when looking straight up.
	FRotator ThrowRotation = ViewRotation;
	const float ViewPitch = FRotator::NormalizeAxis(ThrowRotation.Pitch);
	ThrowRotation.Pitch = FMath::Clamp(D->ThrowPitchOffset + ViewPitch * (90.f - D->ThrowPitchOffset) / 90.f, -89.f, 89.f);

	// Starts a little in front of the camera (lower for weaker throws), never inside or behind a wall.
	OutLocation = EyeLocation + ViewRotation.Vector() * D->SpawnForwardOffset - FVector(0.f, 0.f, Tuning.SpawnDrop);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GrenadeSpawn), false, this);
	Params.AddIgnoredActor(Char);
	FHitResult Hit;
	const FCollisionShape Sphere = FCollisionShape::MakeSphere(D->SpawnClearanceRadius);
	if (GetWorld()->SweepSingleByChannel(Hit, EyeLocation, OutLocation, FQuat::Identity, ECC_Visibility, Sphere, Params)
		|| GetWorld()->OverlapBlockingTestByChannel(OutLocation, FQuat::Identity, ECC_Visibility, Sphere, Params))
	{
		OutLocation = EyeLocation;
	}

	OutVelocity = ThrowRotation.Vector() * Tuning.Speed * D->SpeedUnitScale + Char->GetVelocity() * D->OwnerVelocityScale;
}

bool AFPSWeapon::ServerBeginThrow(EGrenadeThrowMode Mode)
{
	// The server's copy isn't "equipped" for remote players (only the slot replicates); the character checks the slot.
	if (ServerGrenadeCount < 0) { ServerGrenadeCount = GetGrenadeData()->MaxCount; }
	if (!bThrowable || ServerGrenadeCount == 0 || GetWorldTimerManager().IsTimerActive(TimerHandle_ServerRelease))
	{
		return false;
	}
	ServerThrowMode = Mode;
	// Same frame as the third-person Notify_Release, so other players see it leave the hand.
	GetWorldTimerManager().SetTimer(TimerHandle_ServerRelease, this, &AFPSWeapon::ServerReleaseGrenade,
		FMath::Max(GetReleaseDelay(Mode, false), KINDA_SMALL_NUMBER), false);
	return true;
}

void AFPSWeapon::ServerReleaseGrenade()
{
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char || Char->IsDead())
	{
		return;
	}
	FVector Location, Velocity;
	ComputeThrow(ServerThrowMode, Location, Velocity);
	SpawnGrenade(Location, Velocity, Char->GetController());
	if (!GetGrenadeData()->bInfiniteSupply)
	{
		ServerGrenadeCount = FMath::Max(ServerGrenadeCount - 1, 0);
	}
	UE_LOG(LogTemp, Log, TEXT("[GRENADE] server release %s mode %s speed=%.0f at %s t=%.3f"), *GetName(),
		*UEnum::GetValueAsString(ServerThrowMode), Velocity.Size(), *Location.ToString(), GetWorld()->TimeSeconds);
}

void AFPSWeapon::ServerDropLive()
{
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (ServerGrenadeCount < 0) { ServerGrenadeCount = GetGrenadeData()->MaxCount; }
	if (!Char || Char->IsDead() || ServerGrenadeCount == 0)
	{
		return;
	}
	ServerCancelThrow();
	SpawnGrenade(Char->GetActorLocation(), FVector::ZeroVector, Char->GetController());
	if (!GetGrenadeData()->bInfiniteSupply)
	{
		ServerGrenadeCount = FMath::Max(ServerGrenadeCount - 1, 0);
	}
}

void AFPSWeapon::ServerCancelThrow()
{
	GetWorldTimerManager().ClearTimer(TimerHandle_ServerRelease);
}

void AFPSWeapon::SpawnGrenade(const FVector& Location, const FVector& Velocity, AController* InstigatorController, bool bThrown)
{
	const UFPSGrenadeData* D = GetGrenadeData();
	FActorSpawnParameters Params;
	Params.Owner = GetOwner();
	Params.Instigator = Cast<APawn>(GetOwner());
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// The fuse starts now, at release (not when the pin was pulled).
	if (AFPSGrenade* Grenade = GetWorld()->SpawnActor<AFPSGrenade>(AFPSGrenade::StaticClass(), Location, Velocity.Rotation(), Params))
	{
		Grenade->Launch(GrenadeMesh, Velocity, D->FuseTime, Damage, ExplosionRadius, InstigatorController, ExplosionSound, MuzzleFlashMaterial,
			D->GravityScale, D->Bounciness, D->Friction);
	}
}

bool AFPSWeapon::GetTrajectoryPreview(TArray<FVector>& OutPoints) const
{
	OutPoints.Reset();
	const UFPSGrenadeData* D = GetGrenadeData();
	const bool bAiming = GrenadeState == EGrenadeState::Holding || (GrenadeState == EGrenadeState::PinPull && bPinPulled);
	if (!bThrowable || IsHidden() || !D->bShowTrajectory || !bAiming)
	{
		return false;
	}
	FVector Start, Velocity;
	ComputeThrow(ThrowMode, Start, Velocity);
	FPredictProjectilePathParams PathParams(4.f, Start, Velocity, D->PreviewMaxTime, ECC_Visibility, GetOwner());
	PathParams.OverrideGravityZ = GetWorld()->GetGravityZ() * D->GravityScale;
	PathParams.SimFrequency = D->PreviewSimFrequency;
	FPredictProjectilePathResult Result;
	UGameplayStatics::PredictProjectilePath(this, PathParams, Result);
	for (const FPredictProjectilePathPointData& Point : Result.PathData)
	{
		OutPoints.Add(Point.Location);
	}
	return OutPoints.Num() > 1;
}

void AFPSWeapon::DrawGrenadeDebug() const
{
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(9101, 0.f, FColor::Cyan, FString::Printf(TEXT("Grenade %s  mode=%s  t=%.2f  pin=%d  count=%d/%d"),
			*UEnum::GetValueAsString(GrenadeState), *UEnum::GetValueAsString(ThrowMode), GrenadeStateTime, bPinPulled ? 1 : 0, GrenadeCount, GetGrenadeMaxCount()));
	}
	TArray<FVector> Points;
	if (GetTrajectoryPreview(Points))
	{
		for (int32 i = 1; i < Points.Num(); ++i)
		{
			DrawDebugLine(GetWorld(), Points[i - 1], Points[i], FColor::Yellow, false, 0.f, 0, 1.5f);
		}
	}
}
