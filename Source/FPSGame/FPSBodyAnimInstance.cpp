#include "FPSBodyAnimInstance.h"
#include "FPSCharacter.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "TwoBoneIK.h"
#include "Misc/Paths.h"

namespace
{

	void SampleSequence(const UAnimSequence* Seq, float Time, FPoseContext& Out)
	{
		FAnimationPoseData Data(Out);
		Seq->GetAnimationPose(Data, FAnimExtractContext(double(Time), false, FDeltaTimeRecord(), true));
		// These clips carry their travel in the root bone (root motion). The capsule already moves the
		// player, so pin the root in place; otherwise the body drifts metres ahead and snaps back each loop.
		if (Out.Pose.GetNumBones() > 0)
		{
			Out.Pose[FCompactPoseBoneIndex(0)].SetTranslation(FVector::ZeroVector);
		}
	}

	// Wraps a time into a looping clip.
	float LoopTime(const UAnimSequence* Seq, float Time)
	{
		const float Len = Seq ? Seq->GetPlayLength() : 0.f;
		return Len > 0.f ? FMath::Fmod(FMath::Max(Time, 0.f), Len) : 0.f;
	}

	// Samples one clip; a clip that walks its pelvis forward gets that travel taken out (plays in place).
	void SampleInPlace(const FFPSAnimSample& S, FPoseContext& Out)
	{
		SampleSequence(S.Seq, S.Time, Out);
		const float Len = S.Seq->GetPlayLength();
		if (!S.PelvisDrift.IsNearlyZero() && Len > 0.f)
		{
			const int32 MeshIndex = Out.Pose.GetBoneContainer().GetPoseBoneIndexForBoneName(TEXT("pelvis"));
			if (MeshIndex != INDEX_NONE)
			{
				const FCompactPoseBoneIndex Pelvis = Out.Pose.GetBoneContainer().MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIndex));
				FTransform& P = Out.Pose[Pelvis];
				P.SetTranslation(P.GetTranslation() - S.PelvisDrift * (S.Time / Len));
			}
		}
	}

	// Weighted blend of several clips into Out. Returns false if nothing was sampled.
	bool BlendSamples(const TArray<FFPSAnimSample>& Samples, FPoseContext& Out)
	{
		float Total = 0.f;
		for (const FFPSAnimSample& S : Samples)
		{
			if (!S.Seq || S.Weight <= 0.f)
			{
				continue;
			}
			if (Total <= 0.f)
			{
				SampleInPlace(S, Out);
				Total = S.Weight;
				continue;
			}
			FPoseContext Pose(Out);
			SampleInPlace(S, Pose);
			Total += S.Weight;
			const float Alpha = S.Weight / Total;
			for (FCompactPoseBoneIndex B : Out.Pose.ForEachBoneIndex())
			{
				Out.Pose[B].BlendWith(Pose.Pose[B], Alpha);
			}
		}
		return Total > 0.f;
	}

	// Clockwise from forward, 45 degrees apart.
	const TCHAR* const DirNames[8] = { TEXT("Fwd"), TEXT("Fwd_Right"), TEXT("Right"), TEXT("Bwd_Right"), TEXT("Bwd"), TEXT("Bwd_Left"), TEXT("Left"), TEXT("Fwd_Left") };

	// Right-hand position relative to the right shoulder: X = forward, Y = out to the right, Z = up (cm),
	// plus a chest twist towards the right side (degrees).
	struct FArmKey
	{
		float Time;
		FVector Hand;
		float Twist;
	};

	// Grenade throws start from the cocked hold (pin already out) and release around 0.1 s in.
	// Strong: overhand from behind the head, snap forward over the shoulder, follow through across.
	const FArmKey ThrowKeys[] = {
		{ 0.00f, FVector(-18.f, 18.f, 24.f), 28.f },
		{ 0.10f, FVector(34.f, 6.f, 26.f), -8.f },
		{ 0.28f, FVector(40.f, -22.f, -22.f), -26.f },
		{ 0.75f, FVector(28.f, 4.f, -12.f), -6.f },
	};
	// Medium: a lower overhand, released at shoulder height.
	const FArmKey ThrowMediumKeys[] = {
		{ 0.00f, FVector(-10.f, 20.f, 8.f), 20.f },
		{ 0.10f, FVector(36.f, 8.f, 6.f), -6.f },
		{ 0.28f, FVector(38.f, -16.f, -20.f), -18.f },
		{ 0.75f, FVector(28.f, 4.f, -12.f), -6.f },
	};
	// Soft: underhand toss, swings from low behind the hip forward and up.
	const FArmKey ThrowSoftKeys[] = {
		{ 0.00f, FVector(-8.f, 14.f, -40.f), 8.f },
		{ 0.12f, FVector(34.f, 6.f, -22.f), -4.f },
		{ 0.30f, FVector(40.f, 2.f, -4.f), -8.f },
		{ 0.80f, FVector(28.f, 4.f, -12.f), -4.f },
	};
	// Pin pulled, waiting: arm cocked for the chosen throw.
	const FVector GrenadeCockedStrong(-18.f, 18.f, 24.f);
	const FVector GrenadeCockedMedium(-10.f, 20.f, 8.f);
	const FVector GrenadeCockedSoft(-8.f, 14.f, -40.f);

	// Knife SlashA: draw back out to the right, fast diagonal slash across to the low left, recover.
	// SlashB is the same swing mirrored (right-to-left); see the Out sign flip in Evaluate.
	const FArmKey KnifeKeys[] = {
		{ 0.00f, FVector(30.f, 8.f, -2.f), 0.f },
		{ 0.10f, FVector(22.f, 38.f, 16.f), 16.f },
		{ 0.24f, FVector(46.f, -24.f, -16.f), -22.f },
		{ 0.45f, FVector(30.f, 6.f, -6.f), -4.f },
	};

	// Knife stab: wind-up pulled back by the hip, then a straight thrust forward (hit around 0.45 s), recover.
	const FArmKey StabKeys[] = {
		{ 0.00f, FVector(30.f, 8.f, -2.f), 0.f },
		{ 0.35f, FVector(4.f, 14.f, -10.f), 18.f },
		{ 0.45f, FVector(52.f, 2.f, -2.f), -10.f },
		{ 0.65f, FVector(46.f, 4.f, -4.f), -6.f },
		{ 0.95f, FVector(30.f, 8.f, -6.f), 0.f },
	};

	// Idle hold: knife carried low in front, grenade held near the chest.
	const FVector KnifeHold(28.f, 10.f, -26.f);
	// Grenade: right hand in front of the chest, arm slightly lowered.
	const FVector GrenadeHold(24.f, 6.f, -16.f);

	// Smoothly interpolated hand offset and twist at Time.
	void SampleArmKeys(const FArmKey* Keys, int32 Num, float Time, FVector& OutHand, float& OutTwist)
	{
		if (Time <= Keys[0].Time)
		{
			OutHand = Keys[0].Hand;
			OutTwist = Keys[0].Twist;
			return;
		}
		for (int32 i = 0; i + 1 < Num; ++i)
		{
			if (Time < Keys[i + 1].Time)
			{
				const float A = (Time - Keys[i].Time) / (Keys[i + 1].Time - Keys[i].Time);
				const float S = A * A * (3.f - 2.f * A);
				OutHand = FMath::Lerp(Keys[i].Hand, Keys[i + 1].Hand, S);
				OutTwist = FMath::Lerp(Keys[i].Twist, Keys[i + 1].Twist, S);
				return;
			}
		}
		OutHand = Keys[Num - 1].Hand;
		OutTwist = Keys[Num - 1].Twist;
	}

	FCompactPoseBoneIndex FindBone(const FBoneContainer& Bones, const TCHAR* Name)
	{
		const int32 MeshIndex = Bones.GetPoseBoneIndexForBoneName(FName(Name));
		return MeshIndex == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIndex));
	}
}

UAnimSequence* UFPSBodyAnimInstance::LoadBodyAnim(const FString& Path) const
{
	// A body on another skeleton (Team B's survivalist) uses the same clips converted to it, kept flat in
	// /Game/Characters/Survivalist/Anims under the same names.
	const USkeletalMeshComponent* Comp = GetSkelMeshComponent();
	const USkeleton* Skel = Comp && Comp->GetSkeletalMeshAsset() ? Comp->GetSkeletalMeshAsset()->GetSkeleton() : nullptr;
	if (Skel && Skel->GetName().Contains(TEXT("Survivalist")))
	{
		const FString Name = FPaths::GetExtension(Path);
		return LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("/Game/Characters/Survivalist/Anims/%s.%s"), *Name, *Name));
	}
	return LoadObject<UAnimSequence>(nullptr, *Path);
}

void UFPSBodyAnimInstance::LoadAnims()
{
	static const TCHAR* Base = TEXT("/Game/Characters/Mannequins/Anims/Rifle/");
	TArray<TPair<FName, FString>> Paths = {
		{ TEXT("Idle"), TEXT("MF_Rifle_Idle_ADS") },
		{ TEXT("JumpStart"), TEXT("Jump/MM_Rifle_Jump_Start") },
		{ TEXT("JumpRise"), TEXT("Jump/MM_Rifle_Jump_Start_Loop") },
		{ TEXT("JumpApex"), TEXT("Jump/MM_Rifle_Jump_Apex") },
		{ TEXT("Fall"), TEXT("Jump/MM_Rifle_Jump_Fall_Loop") },
		{ TEXT("Land"), TEXT("Jump/MM_Rifle_Jump_RecoveryAdditive") },
		{ TEXT("Fire"), TEXT("MM_Rifle_Fire") },
		{ TEXT("Reload"), TEXT("MM_Rifle_Reload") },
	};
	for (int32 D = 0; D < 8; ++D)
	{
		Paths.Add({ FName(*FString::Printf(TEXT("Walk%d"), D)), FString::Printf(TEXT("Walk/MF_Rifle_Walk_%s"), DirNames[D]) });
		Paths.Add({ FName(*FString::Printf(TEXT("Jog%d"), D)), FString::Printf(TEXT("Jog/MF_Rifle_Jog_%s"), DirNames[D]) });
	}
	// Unarmed set for the knife and grenade: relaxed arms instead of the rifle pose.
	static const TCHAR* UnarmedBase = TEXT("/Game/Characters/Mannequins/Anims/Unarmed/");
	TArray<TPair<FName, FString>> UnarmedPaths = { { TEXT("U_Idle"), TEXT("MM_Idle") } };
	for (int32 D = 0; D < 8; ++D)
	{
		UnarmedPaths.Add({ FName(*FString::Printf(TEXT("U_Walk%d"), D)), FString::Printf(TEXT("Walk/MF_Unarmed_Walk_%s"), DirNames[D]) });
		UnarmedPaths.Add({ FName(*FString::Printf(TEXT("U_Jog%d"), D)), FString::Printf(TEXT("Jog/MF_Unarmed_Jog_%s"), DirNames[D]) });
	}
	for (const TPair<FName, FString>& P : UnarmedPaths)
	{
		const FString Name = FPaths::GetBaseFilename(P.Value);
		if (UAnimSequence* Seq = LoadBodyAnim(*FString::Printf(TEXT("%s%s.%s"), UnarmedBase, *P.Value, *Name)))
		{
			Anims.Add(P.Key, Seq);
		}
	}
	for (const TPair<FName, FString>& P : Paths)
	{
		const FString Name = FPaths::GetBaseFilename(P.Value);
		if (UAnimSequence* Seq = LoadBodyAnim(*FString::Printf(TEXT("%s%s.%s"), Base, *P.Value, *Name)))
		{
			Anims.Add(P.Key, Seq);
		}
	}
	// Crouch (Mixamo clips retargeted onto the mannequin): hips and legs only, see Evaluate.
	static const TCHAR* CrouchBase = TEXT("/Game/Characters/Mannequins/Anims/Crouch/");
	const TPair<FName, const TCHAR*> CrouchPaths[] = {
		{ TEXT("C_Idle"), TEXT("RTG_Pistol_Kneeling_Idle") },
		{ TEXT("C_Fwd"), TEXT("RTG_Crouch_Walking") },
		{ TEXT("C_Bwd"), TEXT("RTG_Walk_Crouching_Backward") },
		{ TEXT("C_Right"), TEXT("RTG_Walk_Crouching_Right") },
	};
	for (const TPair<FName, const TCHAR*>& P : CrouchPaths)
	{
		if (UAnimSequence* Seq = LoadBodyAnim(*FString::Printf(TEXT("%s%s.%s"), CrouchBase, P.Value, P.Value)))
		{
			Anims.Add(P.Key, Seq);
			// How far the pelvis travels across the clip (ground plane only), so it can be played in place.
			const int32 PelvisIndex = Seq->GetSkeleton() ? Seq->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(TEXT("pelvis")) : INDEX_NONE;
			if (PelvisIndex != INDEX_NONE)
			{
				FTransform Start, End;
				Seq->GetBoneTransform(Start, FSkeletonPoseBoneIndex(PelvisIndex), 0.0, false);
				Seq->GetBoneTransform(End, FSkeletonPoseBoneIndex(PelvisIndex), double(Seq->GetPlayLength()), false);
				FVector Drift = End.GetTranslation() - Start.GetTranslation();
				Drift.Z = 0.f;
				if (Drift.Size() > 10.f)
				{
					PelvisDrift.Add(Seq, Drift);
				}
				UE_LOG(LogTemp, Warning, TEXT("[ANIM] crouch clip %s len %.2f pelvis drift %s"), P.Value, Seq->GetPlayLength(), *Drift.ToString());
			}
		}
	}
	// Deaths: named by the side the shot came from (Front = hit from the front, falls backwards).
	const TPair<FName, FString> DeathPaths[] = {
		{ TEXT("D_Front1"), TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01.MM_Death_Front_01") },
		{ TEXT("D_Front2"), TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_02.MM_Death_Front_02") },
		{ TEXT("D_Front3"), TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_03.MM_Death_Front_03") },
		{ TEXT("D_Back"), TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Back_01.MM_Death_Back_01") },
		{ TEXT("D_Left"), TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Left_01.MM_Death_Left_01") },
		{ TEXT("D_Right"), TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Right_01.MM_Death_Right_01") },
		{ TEXT("D_Crouch"), TEXT("/Game/Characters/Mannequins/Anims/Crouch/RTG_Crouch_Death.RTG_Crouch_Death") },
		{ TEXT("D_CrouchFront"), TEXT("/Game/Characters/Mannequins/Anims/Crouch/RTG_Death_Crouching_Headshot_Front.RTG_Death_Crouching_Headshot_Front") },
	};
	for (const TPair<FName, FString>& P : DeathPaths)
	{
		if (UAnimSequence* Seq = LoadBodyAnim(*P.Value))
		{
			Anims.Add(P.Key, Seq);
		}
	}
	FireAnim = Anims.FindRef(TEXT("Fire"));
	ReloadAnim = Anims.FindRef(TEXT("Reload"));
	// Knife slash and grenade throw are keyframed on the right arm in Evaluate (no punch clips).
	MeleeAnim = nullptr;
	ThrowAnim = nullptr;
	UE_LOG(LogTemp, Warning, TEXT("[ANIM] %s loaded %d body anims"), *GetNameSafe(GetOwningActor()), Anims.Num());
}

void UFPSBodyAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const AFPSCharacter* Char = Cast<AFPSCharacter>(TryGetPawnOwner());
	if (!Char)
	{
		return;
	}
	if (Anims.Num() == 0)
	{
		LoadAnims();
	}

	if (DeathAnim)
	{
		// Hold the last frame; the character switches to ragdoll before the clip ends.
		DeathTime = FMath::Min(DeathTime + DeltaSeconds, DeathAnim->GetPlayLength());
		return;
	}

	UpdateLocomotion(Char, DeltaSeconds);
	UpdateAir(Char, DeltaSeconds);

	// Diagnostic: once a second, what speed other players' bodies are animated with on this machine.
	if (!Char->IsLocallyControlled())
	{
		DebugLogTimer += DeltaSeconds;
		if (DebugLogTimer >= 1.f)
		{
			DebugLogTimer = 0.f;
			UE_LOG(LogTemp, Warning, TEXT("[ANIM] %s role=%d netmode=%d speed=%.0f smoothed=%.0f samples=%d"),
				*Char->GetName(), (int32)Char->GetLocalRole(), (int32)Char->GetNetMode(),
				Char->GetVelocity().Size2D(), SmoothVelocity.Size2D(), LocoSamples.Num());
		}
	}

	// Crouch: smooth toward the replicated crouch state (a little slower going up than down).
	Crouch = FMath::FInterpTo(Crouch, Char->bIsCrouched ? 1.f : 0.f, DeltaSeconds, Char->bIsCrouched ? 9.f : 7.f);

	// Shots restart the fire clip.
	if (Char->GetBodyFireTime() > LastSeenShot)
	{
		LastSeenShot = Char->GetBodyFireTime();
		FireTime = 0.f;
	}
	FireTime += DeltaSeconds;

	if (Char->GetBodyReloadTime() > LastSeenReload)
	{
		LastSeenReload = Char->GetBodyReloadTime();
		ReloadTime = 0.f;
	}
	ReloadTime += DeltaSeconds;

	if (Char->GetBodyMeleeTime() > LastSeenMelee)
	{
		LastSeenMelee = Char->GetBodyMeleeTime();
		MeleeTime = 0.f;
	}
	MeleeTime += DeltaSeconds;

	bIsKnifeEquipped = Char->IsKnifeEquipped();
	AttackType = Char->GetKnifeAttackType();
	bIsInspecting = bIsKnifeEquipped && Char->IsKnifeInspecting();
	bIsHoldingGrenade = Char->IsHoldingGrenade();
	ThrowMode = Char->GetGrenadeThrowMode();
	bPinPulled = bIsHoldingGrenade && Char->IsGrenadePinPulled();
	if (Char->GetBodyPinPullTime() > LastSeenPinPull)
	{
		LastSeenPinPull = Char->GetBodyPinPullTime();
		PinPullTime = 0.f;
	}
	PinPullTime += DeltaSeconds;

	if (Char->GetBodyThrowTime() > LastSeenThrow)
	{
		LastSeenThrow = Char->GetBodyThrowTime();
		ThrowTime = 0.f;
	}
	ThrowTime += DeltaSeconds;
}

float UFPSBodyAnimInstance::PlayDeath(const FVector& ShotDirection, bool bCrouched)
{
	if (Anims.Num() == 0)
	{
		LoadAnims();
	}
	const APawn* Owner = TryGetPawnOwner();
	// Shot travel in the body's frame: X forward, Y right. A shot from the front travels backwards (X < 0).
	const FVector Local = Owner ? Owner->GetActorRotation().UnrotateVector(ShotDirection.GetSafeNormal2D()) : FVector(-1.f, 0.f, 0.f);
	FName Key;
	if (bCrouched)
	{
		Key = Local.X < -0.5f ? FName(TEXT("D_CrouchFront")) : FName(TEXT("D_Crouch"));
	}
	else if (FMath::Abs(Local.X) >= FMath::Abs(Local.Y))
	{
		if (Local.X > 0.f)
		{
			Key = TEXT("D_Back");
		}
		else
		{
			// Three falls for the most common case; pick by the shot so every machine picks the same one.
			static const FName Fronts[3] = { TEXT("D_Front1"), TEXT("D_Front2"), TEXT("D_Front3") };
			Key = Fronts[FMath::Abs(FMath::FloorToInt(ShotDirection.X * 7.f + ShotDirection.Y * 13.f)) % 3];
		}
	}
	else
	{
		// Travelling right means the shot came from the left.
		Key = Local.Y > 0.f ? FName(TEXT("D_Left")) : FName(TEXT("D_Right"));
	}
	DeathAnim = Anims.FindRef(Key);
	DeathTime = 0.f;
	UE_LOG(LogTemp, Warning, TEXT("[DEATH] %s clip %s (shot local %s, crouched %d)"), *GetNameSafe(Owner), *GetNameSafe(DeathAnim), *Local.ToString(), bCrouched);
	return DeathAnim ? DeathAnim->GetPlayLength() : 0.f;
}

void UFPSBodyAnimInstance::UpdateLocomotion(const AFPSCharacter* Char, float DeltaSeconds)
{
	// Smoothed local-space velocity: no snapping between directions or speeds.
	const FVector Vel = Char->GetVelocity();
	const FVector Local = Char->GetActorRotation().UnrotateVector(FVector(Vel.X, Vel.Y, 0.f));
	SmoothVelocity = FMath::VInterpTo(SmoothVelocity, Local, DeltaSeconds, 10.f);
	const float Speed = SmoothVelocity.Size2D();

	LocoSamples.Reset();
	HeldKind = Char->GetHeldKind();
	// Every weapon walks with the armed rifle locomotion; knife / grenade only change the arms in Evaluate.
	const bool bUnarmed = false;
	HoldWeight = FMath::FInterpTo(HoldWeight, HeldKind != 0 ? 1.f : 0.f, DeltaSeconds, 10.f);
	const TCHAR* Prefix = bUnarmed ? TEXT("U_") : TEXT("");
	UAnimSequence* Idle = Anims.FindRef(FName(*FString::Printf(TEXT("%sIdle"), Prefix)));
	IdleTime += DeltaSeconds;

	// Idle fades out between 10 and 90 cm/s.
	const float MoveWeight = FMath::Clamp((Speed - 10.f) / 80.f, 0.f, 1.f);
	if (Idle && MoveWeight < 1.f)
	{
		LocoSamples.Add({ Idle, LoopTime(Idle, IdleTime), 1.f - MoveWeight });
	}
	if (MoveWeight <= 0.f)
	{
		UpdateCrouchLocomotion(Speed, 0.f, MoveWeight, DeltaSeconds);
		return;
	}

	// Walk -> jog between 300 and 460 cm/s; crouching always walks.
	const float JogAlpha = Char->bIsCrouched ? 0.f : FMath::Clamp((Speed - 300.f) / 160.f, 0.f, 1.f);

	// Direction: blend the two nearest of the 8 directional clips.
	const float Angle = FMath::RadiansToDegrees(FMath::Atan2(SmoothVelocity.Y, SmoothVelocity.X)); // 0 = forward, +90 = right
	const float Slot = FMath::Fmod(Angle + 360.f, 360.f) / 45.f;
	const int32 D0 = FMath::FloorToInt(Slot) % 8;
	const int32 D1 = (D0 + 1) % 8;
	const float DirAlpha = Slot - FMath::FloorToFloat(Slot);

	// One shared phase keeps every clip's footsteps in step; play rate follows real speed so feet do not slide.
	UAnimSequence* WalkRef = Anims.FindRef(FName(*FString::Printf(TEXT("%sWalk0"), Prefix)));
	UAnimSequence* JogRef = Anims.FindRef(FName(*FString::Printf(TEXT("%sJog0"), Prefix)));
	const float CycleLen = FMath::Lerp(WalkRef ? WalkRef->GetPlayLength() : 1.f, JogRef ? JogRef->GetPlayLength() : 1.f, JogAlpha);
	const float ClipSpeed = FMath::Lerp(300.f, 600.f, JogAlpha);
	const float Rate = FMath::Clamp(Speed / ClipSpeed, 0.5f, 1.4f);
	LocoPhase = FMath::Fmod(LocoPhase + DeltaSeconds * Rate / FMath::Max(CycleLen, 0.1f), 1.f);

	auto AddDir = [&](const TCHAR* Gait, int32 Dir, float Weight)
	{
		if (Weight <= 0.001f)
		{
			return;
		}
		if (UAnimSequence* Seq = Anims.FindRef(FName(*FString::Printf(TEXT("%s%s%d"), Prefix, Gait, Dir))))
		{
			LocoSamples.Add({ Seq, LocoPhase * Seq->GetPlayLength(), Weight });
		}
	};
	AddDir(TEXT("Walk"), D0, MoveWeight * (1.f - JogAlpha) * (1.f - DirAlpha));
	AddDir(TEXT("Walk"), D1, MoveWeight * (1.f - JogAlpha) * DirAlpha);
	AddDir(TEXT("Jog"), D0, MoveWeight * JogAlpha * (1.f - DirAlpha));
	AddDir(TEXT("Jog"), D1, MoveWeight * JogAlpha * DirAlpha);

	UpdateCrouchLocomotion(Speed, Angle, MoveWeight, DeltaSeconds);
}

void UFPSBodyAnimInstance::UpdateCrouchLocomotion(float Speed, float Angle, float MoveWeight, float DeltaSeconds)
{
	CrouchSamples.Reset();
	if (Crouch <= 0.01f)
	{
		return;
	}
	auto Add = [&](FName Key, float Time, float Weight, bool bReverse = false)
	{
		UAnimSequence* Seq = Anims.FindRef(Key);
		if (!Seq || Weight <= 0.001f)
		{
			return;
		}
		const float Len = Seq->GetPlayLength();
		CrouchSamples.Add({ Seq, bReverse ? Len - Time : Time, Weight, PelvisDrift.FindRef(Seq) });
	};
	if (UAnimSequence* Idle = Anims.FindRef(TEXT("C_Idle")))
	{
		Add(TEXT("C_Idle"), LoopTime(Idle, IdleTime), 1.f - MoveWeight);
	}
	if (MoveWeight <= 0.f)
	{
		return;
	}
	// Four clips, 90 degrees apart: forward, right, back, left (left = the right side-step played backwards).
	const float Rate = FMath::Clamp(Speed / CrouchClipSpeed, 0.5f, 1.6f);
	UAnimSequence* Fwd = Anims.FindRef(TEXT("C_Fwd"));
	CrouchPhase = FMath::Fmod(CrouchPhase + DeltaSeconds * Rate / FMath::Max(Fwd ? Fwd->GetPlayLength() : 1.f, 0.1f), 1.f);
	const float Slot = FMath::Fmod(Angle + 360.f, 360.f) / 90.f;
	const int32 D0 = FMath::FloorToInt(Slot) % 4;
	const int32 D1 = (D0 + 1) % 4;
	const float DirAlpha = Slot - FMath::FloorToFloat(Slot);
	auto AddDir = [&](int32 Dir, float Weight)
	{
		static const FName Keys[4] = { TEXT("C_Fwd"), TEXT("C_Right"), TEXT("C_Bwd"), TEXT("C_Right") };
		if (UAnimSequence* Seq = Anims.FindRef(Keys[Dir]))
		{
			Add(Keys[Dir], CrouchPhase * Seq->GetPlayLength(), Weight, Dir == 3);
		}
	};
	AddDir(D0, MoveWeight * (1.f - DirAlpha));
	AddDir(D1, MoveWeight * DirAlpha);
}

void UFPSBodyAnimInstance::UpdateAir(const AFPSCharacter* Char, float DeltaSeconds)
{
	const UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	const bool bInAir = Move && Move->IsFalling();
	const float VZ = Char->GetVelocity().Z;

	if (bInAir && !bWasInAir)
	{
		AirTime = 0.f;
	}
	if (!bInAir && bWasInAir && AirTime > 0.2f)
	{
		LandTime = 0.f; // landing dip
	}
	bWasInAir = bInAir;
	AirTime += DeltaSeconds;
	LandTime += DeltaSeconds;

	// Blend into the air pose fast, out of it a bit slower so landings are not a pop.
	AirWeight = FMath::FInterpTo(AirWeight, bInAir ? 1.f : 0.f, DeltaSeconds, bInAir ? 14.f : 10.f);

	// Take-off clip right after leaving the ground going up, then rising, apex, falling.
	UAnimSequence* Start = Anims.FindRef(TEXT("JumpStart"));
	UAnimSequence* Want = Anims.FindRef(TEXT("Fall"));
	float WantTime = -1.f; // -1 = keep advancing (looping)
	if (bInAir)
	{
		if (VZ > 120.f)
		{
			if (Start && AirTime < Start->GetPlayLength())
			{
				Want = Start;
				WantTime = AirTime;
			}
			else
			{
				Want = Anims.FindRef(TEXT("JumpRise"));
			}
		}
		else if (VZ > -150.f)
		{
			Want = Anims.FindRef(TEXT("JumpApex"));
		}
	}
	if (Want && Want != AirCurrent)
	{
		AirPrevious = AirCurrent;
		AirPreviousTime = AirCurrentTime;
		AirCurrent = Want;
		AirCurrentTime = 0.f;
		AirBlend = AirPrevious ? 0.f : 1.f;
	}
	AirCurrentTime = WantTime >= 0.f ? WantTime : AirCurrentTime + DeltaSeconds;
	AirPreviousTime += DeltaSeconds;
	AirBlend = FMath::Min(1.f, AirBlend + DeltaSeconds / 0.15f);

	AirSamples.Reset();
	if (AirWeight > 0.001f && AirCurrent)
	{
		auto ClipTime = [Start](const UAnimSequence* Seq, float T) { return Seq == Start ? FMath::Min(T, Seq->GetPlayLength()) : LoopTime(Seq, T); };
		if (AirPrevious && AirBlend < 1.f)
		{
			AirSamples.Add({ AirPrevious, ClipTime(AirPrevious, AirPreviousTime), 1.f - AirBlend });
		}
		AirSamples.Add({ AirCurrent, ClipTime(AirCurrent, AirCurrentTime), AirBlend });
	}
}

void FFPSBodyAnimProxy::Initialize(UAnimInstance* InAnimInstance)
{
	FAnimInstanceProxy::Initialize(InAnimInstance);
	MontageSlot = CastChecked<UFPSBodyAnimInstance>(InAnimInstance)->MontageSlot;
	RegisterSlotNodeWithAnimInstance(MontageSlot);
}

void FFPSBodyAnimProxy::UpdateAnimationNode(const FAnimationUpdateContext& InContext)
{
	FAnimInstanceProxy::UpdateAnimationNode(InContext);
	// What a Slot node would do: read the montage weight for our slot and report it back (needed for notifies).
	GetSlotWeight(MontageSlot, SlotNodeWeight, SlotSourceWeight, SlotTotalWeight);
	UpdateSlotNodeWeight(MontageSlot, SlotNodeWeight, 1.f);
}

void FFPSBodyAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	const UFPSBodyAnimInstance* I = CastChecked<UFPSBodyAnimInstance>(InAnimInstance);
	bIsHoldingGrenade = I->bIsHoldingGrenade;
	bPinPulled = I->bPinPulled;
	ThrowMode = I->ThrowMode;
	PinPullTime = I->PinPullTime;
	AttackType = I->AttackType;
	bIsInspecting = I->bIsInspecting;
	Loco = I->LocoSamples;
	Air = I->AirSamples;
	AirWeight = I->AirWeight;
	HeldKind = I->HeldKind;
	HoldWeight = I->HoldWeight;
	GripRef = I->Anims.FindRef(TEXT("Idle"));
	RelaxedArm = I->Anims.FindRef(TEXT("U_Idle"));
	RelaxedTime = LoopTime(RelaxedArm, I->IdleTime);
	Land = I->Anims.FindRef(TEXT("Land"));
	LandTime = I->LandTime;
	{
		const float Len = Land ? Land->GetPlayLength() : 0.f;
		LandWeight = Len > 0.f ? FMath::Clamp((Len - LandTime) / 0.15f, 0.f, 1.f) * 0.8f : 0.f;
	}
	Fire = I->FireAnim;
	FireTime = I->FireTime;
	const float FireLength = Fire ? Fire->GetPlayLength() : 0.f;
	FireWeight = FireLength > 0.f ? FMath::Clamp((FireLength - I->FireTime) / 0.15f, 0.f, 1.f) : 0.f;
	Crouch = I->Crouch;
	CrouchLoco = I->CrouchSamples;
	Death = I->DeathAnim;
	DeathTime = I->DeathTime;
	Reload = I->ReloadAnim;
	ReloadTime = I->ReloadTime;
	const float ReloadLength = Reload ? Reload->GetPlayLength() : 0.f;
	ReloadWeight = ReloadLength > 0.f ? FMath::Clamp(FMath::Min(ReloadTime / 0.15f, (ReloadLength - ReloadTime) / 0.25f), 0.f, 1.f) : 0.f;
	// Fade in quickly, fade out over the last 0.2 s of the clip.
	auto ClipWeight = [](const UAnimSequence* Seq, float Time)
	{
		const float Len = Seq ? Seq->GetPlayLength() : 0.f;
		return Len > 0.f ? FMath::Clamp(FMath::Min(Time / 0.08f, (Len - Time) / 0.2f), 0.f, 1.f) : 0.f;
	};
	Melee = I->MeleeAnim;
	MeleeTime = I->MeleeTime;
	MeleeWeight = ClipWeight(Melee, MeleeTime);
	Throw = I->ThrowAnim;
	ThrowTime = I->ThrowTime;
	ThrowWeight = ClipWeight(Throw, ThrowTime);
	// Recoil: a sharp kick right after each shot that settles within 0.12 s.
	Kick = FMath::Clamp(1.f - I->FireTime / 0.12f, 0.f, 1.f);
}

bool FFPSBodyAnimProxy::Evaluate(FPoseContext& Output)
{
	if (Death)
	{
		SampleSequence(Death, DeathTime, Output);
		return true;
	}
	if (!BlendSamples(Loco, Output))
	{
		Output.ResetToRefPose();
		return true;
	}

	// Crouch: hips and legs from the crouch clips; the upper body keeps its standing pose (rifle hold,
	// aim), set back on top of the lowered hips with a slight forward lean.
	if (Crouch > 0.01f && CrouchLoco.Num() > 0)
	{
		FPoseContext CrouchPose(Output);
		const FBoneContainer& CBones = Output.Pose.GetBoneContainer();
		const FCompactPoseBoneIndex CPelvis = FindBone(CBones, TEXT("pelvis"));
		const FCompactPoseBoneIndex CSpine = FindBone(CBones, TEXT("spine_01"));
		if (BlendSamples(CrouchLoco, CrouchPose) && CPelvis.IsValid() && CSpine.IsValid() && CBones.GetParentBoneIndex(CSpine) == CPelvis)
		{
			auto ToComponent = [&](FCompactPoseBoneIndex Bone)
			{
				FTransform CS = Output.Pose[Bone];
				for (FCompactPoseBoneIndex P = CBones.GetParentBoneIndex(Bone); P.IsValid(); P = CBones.GetParentBoneIndex(P))
				{
					CS = CS * Output.Pose[P];
				}
				return CS;
			};
			const FQuat StandingSpineRot = ToComponent(CSpine).GetRotation();

			TArray<bool> Upper;
			Upper.SetNumZeroed(Output.Pose.GetNumBones());
			for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
			{
				const FCompactPoseBoneIndex Parent = CBones.GetParentBoneIndex(B);
				Upper[B.GetInt()] = B == CSpine || (Parent.IsValid() && Upper[Parent.GetInt()]);
			}
			for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
			{
				if (!Upper[B.GetInt()])
				{
					Output.Pose[B].BlendWith(CrouchPose.Pose[B], Crouch);
				}
			}
			// Mesh space: X is sideways, so leaning forward is a turn about X.
			const FTransform PelvisCS = ToComponent(CPelvis);
			const FQuat Lean(FVector::XAxisVector, FMath::DegreesToRadians(10.f * Crouch));
			FTransform SpineCS = Output.Pose[CSpine] * PelvisCS;
			SpineCS.SetRotation(Lean * StandingSpineRot);
			Output.Pose[CSpine] = SpineCS.GetRelativeTransform(PelvisCS);
		}
	}

	// Air pose over the locomotion.
	if (AirWeight > 0.001f && Air.Num() > 0)
	{
		FPoseContext AirPose(Output);
		if (BlendSamples(Air, AirPose))
		{
			for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
			{
				Output.Pose[B].BlendWith(AirPose.Pose[B], AirWeight);
			}
		}
	}

	// Landing dip: additive recovery clip on the whole body.
	if (Land && LandWeight > 0.f && Land->IsValidAdditive())
	{
		FPoseContext LandPose(Output, true);
		SampleSequence(Land, FMath::Min(LandTime, Land->GetPlayLength()), LandPose);
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			FTransform::BlendFromIdentityAndAccumulate(Output.Pose[B], LandPose.Pose[B], ScalarRegister(LandWeight));
		}
	}

	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	const int32 NumBones = Output.Pose.GetNumBones();

	// Upper-body layers on spine_01 and everything above it: fire clip, reload clip, recoil kick.
	const FCompactPoseBoneIndex Spine = FindBone(Bones, TEXT("spine_01"));
	if (Spine.IsValid() && ((Fire && FireWeight > 0.f) || (Reload && ReloadWeight > 0.f) || (Melee && MeleeWeight > 0.f) || (Throw && ThrowWeight > 0.f)))
	{
		TArray<bool> Upper;
		Upper.SetNumZeroed(NumBones);
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
			Upper[B.GetInt()] = B == Spine || (Parent.IsValid() && Upper[Parent.GetInt()]);
		}
		auto Layer = [&](const UAnimSequence* Seq, float Time, float Weight)
		{
			// Additive clips hold offsets (scale stored as +0), so they are added on top, not blended toward.
			const bool bAdditive = Seq->IsValidAdditive();
			FPoseContext LayerPose(Output, bAdditive);
			SampleSequence(Seq, FMath::Min(Time, Seq->GetPlayLength()), LayerPose);
			for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
			{
				if (!Upper[B.GetInt()])
				{
					continue;
				}
				if (bAdditive)
				{
					FTransform::BlendFromIdentityAndAccumulate(Output.Pose[B], LayerPose.Pose[B], ScalarRegister(Weight));
				}
				else
				{
					Output.Pose[B].BlendWith(LayerPose.Pose[B], Weight);
				}
			}
		};
		if (Fire && FireWeight > 0.f)
		{
			Layer(Fire, FireTime, FireWeight);
		}
		if (Reload && ReloadWeight > 0.f)
		{
			Layer(Reload, ReloadTime, ReloadWeight);
		}
		if (Melee && MeleeWeight > 0.f)
		{
			Layer(Melee, MeleeTime, MeleeWeight);
		}
		if (Throw && ThrowWeight > 0.f)
		{
			Layer(Throw, ThrowTime, ThrowWeight);
		}
	}
	const FCompactPoseBoneIndex Chest = FindBone(Bones, TEXT("spine_03"));
	if (Kick > 0.f && Chest.IsValid())
	{
		// Rotate the chest back (about the mesh's sideways X axis) in component space.
		TArray<FTransform> KickCS;
		KickCS.SetNum(NumBones);
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
			KickCS[B.GetInt()] = Parent.IsValid() ? Output.Pose[B] * KickCS[Parent.GetInt()] : Output.Pose[B];
			if (B == Chest)
			{
				break;
			}
		}
		FTransform ChestCS = KickCS[Chest.GetInt()];
		ChestCS.SetRotation(FQuat(FVector::XAxisVector, FMath::DegreesToRadians(-6.f * Kick)) * ChestCS.GetRotation());
		const FCompactPoseBoneIndex ChestParent = Bones.GetParentBoneIndex(Chest);
		Output.Pose[Chest] = ChestCS.GetRelativeTransform(KickCS[ChestParent.GetInt()]);
	}

	// Grenade throw / knife slash on the right arm: twist the chest, then place the hand with two-bone IK.
	const FArmKey* ArmKeys = nullptr;
	int32 ArmNum = 0;
	float ArmTime = 0.f;
	const FArmKey* ModeKeys = ThrowMode == EGrenadeThrowMode::Strong ? ThrowKeys : ThrowMode == EGrenadeThrowMode::Medium ? ThrowMediumKeys : ThrowSoftKeys;
	const int32 ModeNum = ThrowMode == EGrenadeThrowMode::Strong ? UE_ARRAY_COUNT(ThrowKeys) : ThrowMode == EGrenadeThrowMode::Medium ? UE_ARRAY_COUNT(ThrowMediumKeys) : UE_ARRAY_COUNT(ThrowSoftKeys);
	if (ThrowTime < ModeKeys[ModeNum - 1].Time)
	{
		ArmKeys = ModeKeys;
		ArmNum = ModeNum;
		ArmTime = ThrowTime;
	}
	else if (AttackType == EKnifeAttack::Stab && MeleeTime < StabKeys[UE_ARRAY_COUNT(StabKeys) - 1].Time)
	{
		ArmKeys = StabKeys;
		ArmNum = UE_ARRAY_COUNT(StabKeys);
		ArmTime = MeleeTime;
	}
	else if (MeleeTime < KnifeKeys[UE_ARRAY_COUNT(KnifeKeys) - 1].Time)
	{
		ArmKeys = KnifeKeys;
		ArmNum = UE_ARRAY_COUNT(KnifeKeys);
		ArmTime = MeleeTime;
	}
	const bool bMirrorArm = ArmKeys == KnifeKeys && AttackType == EKnifeAttack::SlashB;
	const FCompactPoseBoneIndex UpperArm = FindBone(Bones, TEXT("upperarm_r"));
	const FCompactPoseBoneIndex LowerArm = FindBone(Bones, TEXT("lowerarm_r"));
	const FCompactPoseBoneIndex HandBone = FindBone(Bones, TEXT("hand_r"));
	const FCompactPoseBoneIndex TwistBone = FindBone(Bones, TEXT("spine_03"));
	const bool bHolding = HeldKind != 0 && HoldWeight > 0.01f;
	// Knife / grenade: the left arm hangs relaxed instead of holding an invisible rifle.
	const FCompactPoseBoneIndex LeftClavicle = FindBone(Bones, TEXT("clavicle_l"));
	if (bHolding && RelaxedArm && LeftClavicle.IsValid())
	{
		FPoseContext Relaxed(Output);
		SampleSequence(RelaxedArm, RelaxedTime, Relaxed);
		TArray<bool> LeftArm;
		LeftArm.SetNumZeroed(NumBones);
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
			LeftArm[B.GetInt()] = B == LeftClavicle || (Parent.IsValid() && LeftArm[Parent.GetInt()]);
			// Below the clavicle (its own local rotation stays from the rifle pose so the shoulder line matches).
			if (LeftArm[B.GetInt()] && B != LeftClavicle)
			{
				Output.Pose[B].BlendWith(Relaxed.Pose[B], HoldWeight);
			}
		}
	}
	if ((ArmKeys || bHolding) && UpperArm.IsValid() && LowerArm.IsValid() && HandBone.IsValid())
	{
		FVector HandOffset = HeldKind == 1 ? KnifeHold : GrenadeHold;
		if (HeldKind == 1 && bIsInspecting)
		{
			HandOffset = FVector(26.f, 2.f, -8.f); // Knife brought up in front to look at it.
		}
		if (HeldKind == 2 && bPinPulled)
		{
			// Pin out, waiting to throw: wind the arm back for the chosen throw (eases in over the pin pull).
			const FVector Cocked = ThrowMode == EGrenadeThrowMode::Strong ? GrenadeCockedStrong : ThrowMode == EGrenadeThrowMode::Medium ? GrenadeCockedMedium : GrenadeCockedSoft;
			HandOffset = FMath::Lerp(GrenadeHold, Cocked, FMath::SmoothStep(0.f, 0.3f, PinPullTime));
		}
		float Twist = 0.f;
		float W = HoldWeight;
		if (ArmKeys)
		{
			// The action blends in from (and back out to) the hold pose.
			const float Length = ArmKeys[ArmNum - 1].Time;
			const float ActionW = FMath::Clamp(FMath::Min(ArmTime / 0.06f, (Length - ArmTime) / 0.15f), 0.f, 1.f);
			FVector ActionHand;
			float ActionTwist = 0.f;
			SampleArmKeys(ArmKeys, ArmNum, ArmTime, ActionHand, ActionTwist);
			if (bMirrorArm)
			{
				// Right-to-left slash: start across the body, finish out to the right.
				ActionHand.Y = -ActionHand.Y + 2.f * KnifeHold.Y;
				ActionTwist = -ActionTwist;
			}
			HandOffset = FMath::Lerp(HandOffset, ActionHand, ActionW);
			Twist = ActionTwist * ActionW;
			W = FMath::Max(W, ActionW);
		}

		TArray<FTransform> CS;
		CS.SetNum(NumBones);
		auto Rebuild = [&]()
		{
			for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
			{
				const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
				CS[B.GetInt()] = Parent.IsValid() ? Output.Pose[B] * CS[Parent.GetInt()] : Output.Pose[B];
			}
		};
		Rebuild();

		// Mesh space: +Y forward, +Z up; the right side is whichever X sign the right shoulder has.
		const float Side = CS[UpperArm.GetInt()].GetLocation().X >= 0.f ? 1.f : -1.f;
		// Positive twist turns the chest towards the right side.
		const FQuat TwistQuat(FVector::ZAxisVector, FMath::DegreesToRadians(-Side * Twist));
		if (TwistBone.IsValid() && !FMath::IsNearlyZero(Twist))
		{
			FTransform ChestCS = CS[TwistBone.GetInt()];
			ChestCS.SetRotation(TwistQuat * ChestCS.GetRotation());
			const FCompactPoseBoneIndex ChestParent = Bones.GetParentBoneIndex(TwistBone);
			Output.Pose[TwistBone] = ChestCS.GetRelativeTransform(CS[ChestParent.GetInt()]);
			Rebuild();
		}

		const FVector Forward = TwistQuat.RotateVector(FVector(0.f, 1.f, 0.f));
		const FVector Out = TwistQuat.RotateVector(FVector(Side, 0.f, 0.f));
		const FVector Up(0.f, 0.f, 1.f);
		const FVector Shoulder = CS[UpperArm.GetInt()].GetLocation();
		const FVector Target = Shoulder + Forward * HandOffset.X + Out * HandOffset.Y + Up * HandOffset.Z;
		const FVector Goal = FMath::Lerp(CS[HandBone.GetInt()].GetLocation(), Target, W);
		const FVector Pole = Shoulder - Forward * 20.f + Out * 40.f - Up * 30.f; // elbow out, back and down

		FTransform U = CS[UpperArm.GetInt()], L = CS[LowerArm.GetInt()], H = CS[HandBone.GetInt()];
		AnimationCore::SolveTwoBoneIK(U, L, H, Pole, Goal, false, 1.0, 1.0);

		// Hand orientation from the rifle grip pose (item points forward), turned with the chest twist.
		if (GripRef)
		{
			FPoseContext GripPose(Output);
			SampleSequence(GripRef, 0.f, GripPose);
			FTransform GripHand = FTransform::Identity;
			for (FCompactPoseBoneIndex B = HandBone; B.IsValid(); B = Bones.GetParentBoneIndex(B))
			{
				GripHand = GripHand * GripPose.Pose[B];
			}
			const FQuat Want = TwistQuat * GripHand.GetRotation();
			H.SetRotation(FQuat::Slerp(H.GetRotation(), Want, W).GetNormalized());
		}
		const FCompactPoseBoneIndex UpperParent = Bones.GetParentBoneIndex(UpperArm);
		Output.Pose[UpperArm] = U.GetRelativeTransform(CS[UpperParent.GetInt()]);
		Output.Pose[LowerArm] = L.GetRelativeTransform(U);
		Output.Pose[HandBone] = H.GetRelativeTransform(L);
	}

	// Montage slot (grenade / knife montages): replaces spine_01 and everything above it, so the legs keep running.
	if (SlotNodeWeight > ZERO_ANIMWEIGHT_THRESH && Spine.IsValid())
	{
		FPoseContext MontagePose(Output);
		{
			FPoseContext Source(Output);
			Source.Pose.CopyBonesFrom(Output.Pose);
			Source.Curve.CopyFrom(Output.Curve);
			const FAnimationPoseData SourceData(Source);
			FAnimationPoseData MontageData(MontagePose);
			SlotEvaluatePose(MontageSlot, SourceData, SlotSourceWeight, MontageData, SlotNodeWeight, SlotTotalWeight);
		}
		TArray<bool> Upper;
		Upper.SetNumZeroed(NumBones);
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
			Upper[B.GetInt()] = B == Spine || (Parent.IsValid() && Upper[Parent.GetInt()]);
			if (Upper[B.GetInt()])
			{
				Output.Pose[B] = MontagePose.Pose[B];
			}
		}
	}
	return true;
}
