// Knife half of AFPSWeapon: draw / inspect / slash / stab state (owner), server-authoritative hit at the hit frame.
#include "FPSWeapon.h"
#include "FPSLocalView.h"
#include "FPSCharacter.h"
#include "FPSKnifeData.h"
#include "FPSGrenadeNotifies.h"
#include "FPSTargetDummy.h"
#include "Animation/AnimMontage.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DamageEvents.h"
#include "Engine/StaticMesh.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "TimerManager.h"

namespace
{
	float KnifeMontageLength(const UAnimMontage* Montage, float Fallback)
	{
		return Montage ? Montage->GetPlayLength() / FMath::Max(Montage->RateScale, 0.01f) : Fallback;
	}

	float KnifeNotifyTime(const UAnimMontage* Montage, TSubclassOf<UAnimNotify_GrenadeBase> Class, float Fallback)
	{
		const float Time = UAnimNotify_GrenadeBase::FindNotifyTime(Montage, Class);
		return Time >= 0.f ? Time / FMath::Max(Montage->RateScale, 0.01f) : Fallback;
	}
}

const UFPSKnifeData* AFPSWeapon::GetKnifeData() const
{
	return KnifeData ? KnifeData.Get() : GetDefault<UFPSKnifeData>();
}

void AFPSWeapon::ApplyKnifeSkin()
{
	if (bMelee && KnifeData && KnifeData->KnifeMesh)
	{
		GetDisplayMeshComponent()->SetStaticMesh(KnifeData->KnifeMesh);
	}
}

float AFPSWeapon::GetKnifeWindup(EKnifeAttack Attack, bool bFirstPerson) const
{
	if (Attack != EKnifeAttack::Stab)
	{
		return 0.f;
	}
	const UFPSKnifeData* D = GetKnifeData();
	return KnifeMontageLength((bFirstPerson ? D->FirstPerson : D->ThirdPerson).StabWindup, D->StabWindupTime);
}

float AFPSWeapon::GetKnifeHitDelay(EKnifeAttack Attack, bool bFirstPerson) const
{
	const UFPSKnifeData* D = GetKnifeData();
	const UAnimMontage* M = (bFirstPerson ? D->FirstPerson : D->ThirdPerson).GetAttack(Attack);
	return GetKnifeWindup(Attack, bFirstPerson) + KnifeNotifyTime(M, UAnimNotify_HitCheck::StaticClass(), D->GetTuning(Attack).HitTime);
}

float AFPSWeapon::GetKnifeRecoverDelay(EKnifeAttack Attack, bool bFirstPerson) const
{
	const UFPSKnifeData* D = GetKnifeData();
	const UAnimMontage* M = (bFirstPerson ? D->FirstPerson : D->ThirdPerson).GetAttack(Attack);
	const float Recover = GetKnifeWindup(Attack, bFirstPerson) + KnifeNotifyTime(M, UAnimNotify_Recover::StaticClass(), D->GetTuning(Attack).RecoverTime);
	return FMath::Max(Recover, GetKnifeHitDelay(Attack, bFirstPerson));
}

float AFPSWeapon::GetKnifeTotalTime(EKnifeAttack Attack, bool bFirstPerson) const
{
	const UFPSKnifeData* D = GetKnifeData();
	const UAnimMontage* M = (bFirstPerson ? D->FirstPerson : D->ThirdPerson).GetAttack(Attack);
	const float Total = GetKnifeWindup(Attack, bFirstPerson) + KnifeMontageLength(M, D->GetTuning(Attack).TotalTime);
	return FMath::Max(Total, GetKnifeRecoverDelay(Attack, bFirstPerson));
}

float AFPSWeapon::GetKnifeStateAlpha() const
{
	const UFPSKnifeData* D = GetKnifeData();
	float Duration = 0.12f;
	switch (KnifeState)
	{
	case EKnifeState::Draw: Duration = KnifeDrawDuration; break;
	case EKnifeState::Inspect: Duration = KnifeInspectDuration; break;
	case EKnifeState::Attacking:
	case EKnifeState::Recover: Duration = GetKnifeTotalTime(CurrentAttack, true); break;
	default: break;
	}
	return FMath::Clamp(KnifeStateTime / FMath::Max(Duration, 0.01f), 0.f, 1.f);
}

void AFPSWeapon::SetKnifeState(EKnifeState NewState)
{
	KnifeState = NewState;
	if (NewState != EKnifeState::Recover)
	{
		KnifeStateTime = 0.f; // Recover continues the attack's timeline.
	}
}

void AFPSWeapon::OnKnifeEquipped()
{
	const UFPSKnifeData* D = GetKnifeData();
	bKnifePrimaryHeld = bKnifeSecondaryHeld = false;
	CurrentAttack = EKnifeAttack::None;
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	UAnimMontage* Draw = nullptr;
	if (D->FirstPerson.Draw.Num() > 0)
	{
		Draw = D->FirstPerson.Draw[FMath::RandHelper(D->FirstPerson.Draw.Num())];
	}
	KnifeDrawDuration = KnifeMontageLength(Draw, D->DrawTime);
	SetKnifeState(EKnifeState::Draw);
	if (Char)
	{
		Char->OnKnifeDraw(this, Draw);
	}
}

void AFPSWeapon::CancelKnife()
{
	ServerCancelKnife();
	bKnifePrimaryHeld = bKnifeSecondaryHeld = false;
	CurrentAttack = EKnifeAttack::None;
	SetKnifeState(EKnifeState::Draw);
}

void AFPSWeapon::SetKnifeButton(bool bPrimary, bool bPressed)
{
	(bPrimary ? bKnifePrimaryHeld : bKnifeSecondaryHeld) = bPressed;
	if (bPressed)
	{
		TryKnifeAttack(bPrimary ? EKnifeAttack::SlashA : EKnifeAttack::Stab);
	}
}

void AFPSWeapon::KnifeInspect()
{
	if (KnifeState != EKnifeState::Idle)
	{
		return;
	}
	const UFPSKnifeData* D = GetKnifeData();
	UAnimMontage* Inspect = nullptr;
	if (D->FirstPerson.Inspect.Num() > 0)
	{
		Inspect = D->FirstPerson.Inspect[FMath::RandHelper(D->FirstPerson.Inspect.Num())];
	}
	KnifeInspectDuration = KnifeMontageLength(Inspect, D->InspectTime);
	SetKnifeState(EKnifeState::Inspect);
	if (AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner()))
	{
		Char->OnKnifeInspect(this, Inspect, true);
	}
}

bool AFPSWeapon::TryKnifeAttack(EKnifeAttack Requested)
{
	if (KnifeState == EKnifeState::Draw || KnifeState == EKnifeState::Attacking)
	{
		return false; // Cooldown: nothing until the recover point.
	}
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char || Char->IsDead())
	{
		return false;
	}
	if (KnifeState == EKnifeState::Inspect)
	{
		Char->OnKnifeInspect(this, nullptr, false); // Any action cancels the inspect.
	}
	EKnifeAttack Attack = Requested;
	if (Requested == EKnifeAttack::SlashA)
	{
		// Light slashes alternate: left-to-right, then right-to-left.
		Attack = bNextSlashB ? EKnifeAttack::SlashB : EKnifeAttack::SlashA;
		bNextSlashB = !bNextSlashB;
	}
	CurrentAttack = Attack;
	bKnifeHitDone = false;
	bKnifeRecoverDone = false;
	SetKnifeState(EKnifeState::Attacking);
	LastFireTime = GetWorld()->TimeSeconds;
	Char->OnKnifeAttackStarted(this, Attack);
	return true;
}

void AFPSWeapon::TickKnife(float DeltaSeconds)
{
	const AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char || !Char->IsLocallyControlled())
	{
		return;
	}
	KnifeStateTime += DeltaSeconds;
	switch (KnifeState)
	{
	case EKnifeState::Draw:
		if (KnifeStateTime >= KnifeDrawDuration) { SetKnifeState(EKnifeState::Idle); }
		break;
	case EKnifeState::Inspect:
		if (KnifeStateTime >= KnifeInspectDuration)
		{
			SetKnifeState(EKnifeState::Idle);
			if (AFPSCharacter* MutableChar = Cast<AFPSCharacter>(GetOwner()))
			{
				MutableChar->OnKnifeInspect(this, nullptr, false);
			}
		}
		break;
	case EKnifeState::Attacking:
		if (KnifeStateTime >= GetKnifeHitDelay(CurrentAttack, true)) { OnKnifeHitEvent(); }
		if (KnifeStateTime >= GetKnifeRecoverDelay(CurrentAttack, true)) { OnKnifeRecoverEvent(); }
		break;
	case EKnifeState::Recover:
		// Holding a button keeps attacking from each recover point.
		if (bKnifePrimaryHeld && TryKnifeAttack(EKnifeAttack::SlashA)) { break; }
		if (bKnifeSecondaryHeld && TryKnifeAttack(EKnifeAttack::Stab)) { break; }
		if (KnifeStateTime >= GetKnifeTotalTime(CurrentAttack, true))
		{
			CurrentAttack = EKnifeAttack::None;
			SetKnifeState(EKnifeState::Idle);
		}
		break;
	default:
		break;
	}
}

void AFPSWeapon::HandleKnifeNotify(EGrenadeNotify Notify)
{
	if (KnifeState != EKnifeState::Attacking)
	{
		return;
	}
	if (Notify == EGrenadeNotify::HitCheck)
	{
		OnKnifeHitEvent();
	}
	else if (Notify == EGrenadeNotify::Recover)
	{
		OnKnifeRecoverEvent();
	}
}

void AFPSWeapon::OnKnifeHitEvent()
{
	if (bKnifeHitDone)
	{
		return;
	}
	bKnifeHitDone = true;
	// Owner feedback only (stronger kick when it connects); damage is the server's sweep.
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char)
	{
		return;
	}
	FHitResult Hit;
	if (KnifeSweep(CurrentAttack, Hit))
	{
		Char->AddViewPunch(GetKnifeData()->GetTuning(CurrentAttack).HitKick);
	}
}

void AFPSWeapon::OnKnifeRecoverEvent()
{
	OnKnifeHitEvent();
	if (bKnifeRecoverDone)
	{
		return;
	}
	bKnifeRecoverDone = true;
	SetKnifeState(EKnifeState::Recover);
}

bool AFPSWeapon::KnifeSweep(EKnifeAttack Attack, FHitResult& OutHit) const
{
	const AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char)
	{
		return false;
	}
	const FKnifeAttackTuning& Tuning = GetKnifeData()->GetTuning(Attack);
	FVector Eye;
	FRotator View;
	Char->GetThrowViewPoint(Eye, View);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(KnifeSweep), false, this);
	Params.AddIgnoredActor(Char);
	Params.bReturnPhysicalMaterial = true;
	return GetWorld()->SweepSingleByChannel(OutHit, Eye, Eye + View.Vector() * Tuning.Range, FQuat::Identity, ECC_Visibility,
		FCollisionShape::MakeSphere(Tuning.Radius), Params);
}

bool AFPSWeapon::ServerBeginKnifeAttack(EKnifeAttack Attack)
{
	const float Now = GetWorld()->TimeSeconds;
	const UFPSKnifeData* D = GetKnifeData();
	if (!bMelee || Attack == EKnifeAttack::None || Now < ServerNextKnifeTime || GetWorldTimerManager().IsTimerActive(TimerHandle_ServerKnifeHit))
	{
		UE_LOG(LogTemp, Log, TEXT("[KNIFE] server rejected %s (cooldown %.2f s left)"), *UEnum::GetValueAsString(Attack), ServerNextKnifeTime - Now);
		return false; // Too soon: no extra hits from a client that ignores the recover point.
	}
	ServerKnifeAttack = Attack;
	ServerNextKnifeTime = Now + GetKnifeRecoverDelay(Attack, false) - D->ServerCooldownTolerance;
	// The damaging sweep happens at the third-person Notify_HitCheck frame, which other players see.
	GetWorldTimerManager().SetTimer(TimerHandle_ServerKnifeHit, this, &AFPSWeapon::ServerKnifeHit,
		FMath::Max(GetKnifeHitDelay(Attack, false), KINDA_SMALL_NUMBER), false);
	return true;
}

void AFPSWeapon::ServerCancelKnife()
{
	GetWorldTimerManager().ClearTimer(TimerHandle_ServerKnifeHit);
}

void AFPSWeapon::ServerKnifeHit()
{
	AFPSCharacter* Char = Cast<AFPSCharacter>(GetOwner());
	if (!Char || Char->IsDead())
	{
		return;
	}
	const UFPSKnifeData* D = GetKnifeData();
	const FKnifeAttackTuning& Tuning = D->GetTuning(ServerKnifeAttack);
	FPSNoise::Report(Char, Char->GetActorLocation(), 0.3f, FPSNoise::Knife);
	FHitResult Hit;
	if (!KnifeSweep(ServerKnifeAttack, Hit))
	{
		UE_LOG(LogTemp, Log, TEXT("[KNIFE] %s missed t=%.3f"), *UEnum::GetValueAsString(ServerKnifeAttack), GetWorld()->TimeSeconds);
		return;
	}
	AActor* HitActor = Hit.GetActor();
	// Players, and practice dummies standing in for them.
	const bool bFlesh = Cast<APawn>(HitActor) != nullptr || Cast<AFPSTargetDummy>(HitActor) != nullptr;
	const FVector Direction = (Hit.TraceEnd - Hit.TraceStart).GetSafeNormal();
	if (HitActor)
	{
		float Amount = Tuning.FrontDamage;
		bool bBackstab = false;
		if (bFlesh)
		{
			// Behind the victim when both face roughly the same way.
			bBackstab = FVector::DotProduct(HitActor->GetActorForwardVector().GetSafeNormal2D(), Char->GetActorForwardVector().GetSafeNormal2D()) > D->BackstabDot;
			Amount = bBackstab ? Tuning.BackDamage : Tuning.FrontDamage;
			const FString Bone = Hit.BoneName.ToString().ToLower();
			if (Bone.Contains(TEXT("head")) || Bone.Contains(TEXT("neck")))
			{
				Amount *= D->HeadMultiplier;
			}
		}
		FPointDamageEvent DamageEvent(Amount, Hit, Direction, nullptr);
		HitActor->TakeDamage(Amount, DamageEvent, Char->GetController(), this);
		UE_LOG(LogTemp, Log, TEXT("[KNIFE] %s hit %s for %.0f (backstab=%d) t=%.3f"), *UEnum::GetValueAsString(ServerKnifeAttack),
			*GetNameSafe(HitActor), Amount, bBackstab ? 1 : 0, GetWorld()->TimeSeconds);
	}
	const uint8 Surface = Hit.PhysMaterial.IsValid() ? (uint8)Hit.PhysMaterial->SurfaceType.GetValue() : (uint8)SurfaceType_Default;
	Char->Multicast_KnifeImpact(Hit.ImpactPoint, Hit.ImpactNormal, Direction, Surface, bFlesh, HitActor);
}
