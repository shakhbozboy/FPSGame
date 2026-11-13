#include "FPSBodyAnimInstance.h"
#include "FPSCharacter.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "TwoBoneIK.h"
#include "Misc/Paths.h"

namespace
{
	constexpr float LocoBlendTime = 0.2f;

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

	FCompactPoseBoneIndex FindBone(const FBoneContainer& Bones, const TCHAR* Name)
	{
		const int32 MeshIndex = Bones.GetPoseBoneIndexForBoneName(FName(Name));
		return MeshIndex == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIndex));
	}
}

void UFPSBodyAnimInstance::LoadAnims()
{
	static const TCHAR* Base = TEXT("/Game/Characters/Mannequins/Anims/Rifle/");
	const TPair<FName, FString> Paths[] = {
		{ TEXT("Idle"), TEXT("MF_Rifle_Idle_ADS") },
		{ TEXT("WalkF"), TEXT("Walk/MF_Rifle_Walk_Fwd") }, { TEXT("WalkB"), TEXT("Walk/MF_Rifle_Walk_Bwd") },
		{ TEXT("WalkL"), TEXT("Walk/MF_Rifle_Walk_Left") }, { TEXT("WalkR"), TEXT("Walk/MF_Rifle_Walk_Right") },
		{ TEXT("JogF"), TEXT("Jog/MF_Rifle_Jog_Fwd") }, { TEXT("JogB"), TEXT("Jog/MF_Rifle_Jog_Bwd") },
		{ TEXT("JogL"), TEXT("Jog/MF_Rifle_Jog_Left") }, { TEXT("JogR"), TEXT("Jog/MF_Rifle_Jog_Right") },
		{ TEXT("Fall"), TEXT("Jump/MM_Rifle_Jump_Fall_Loop") },
		{ TEXT("Fire"), TEXT("MM_Rifle_Fire") },
		{ TEXT("Reload"), TEXT("MM_Rifle_Reload") },
	};
	for (const TPair<FName, FString>& P : Paths)
	{
		const FString Name = FPaths::GetBaseFilename(P.Value);
		if (UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("%s%s.%s"), Base, *P.Value, *Name)))
		{
			Anims.Add(P.Key, Seq);
		}
	}
	FireAnim = Anims.FindRef(TEXT("Fire"));
	ReloadAnim = Anims.FindRef(TEXT("Reload"));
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

	// Pick the locomotion clip from movement.
	FName Want = TEXT("Idle");
	const FVector Vel = Char->GetVelocity();
	const float Speed = Vel.Size2D();
	const UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	if (Move && Move->IsFalling())
	{
		Want = TEXT("Fall");
	}
	else if (Speed > 20.f)
	{
		const FVector Local = Char->GetActorRotation().UnrotateVector(Vel);
		const TCHAR* Gait = (Speed > 300.f && !Char->bIsCrouched) ? TEXT("Jog") : TEXT("Walk");
		const TCHAR* Dir = FMath::Abs(Local.X) >= FMath::Abs(Local.Y) ? (Local.X >= 0.f ? TEXT("F") : TEXT("B")) : (Local.Y >= 0.f ? TEXT("R") : TEXT("L"));
		Want = FName(*FString::Printf(TEXT("%s%s"), Gait, Dir));
	}
	UAnimSequence* WantSeq = Anims.FindRef(Want);
	if (WantSeq && WantSeq != Current)
	{
		Previous = Current;
		PreviousTime = CurrentTime;
		Current = WantSeq;
		CurrentTime = 0.f;
		BlendAlpha = Previous ? 0.f : 1.f;
	}
	// Play the clip at the rate that matches how fast the player really moves, so feet don't race.
	float Rate = 1.f;
	if (Want.ToString().StartsWith(TEXT("Walk")))
	{
		Rate = FMath::Clamp(Speed / 300.f, 0.45f, 1.3f);
	}
	else if (Want.ToString().StartsWith(TEXT("Jog")))
	{
		Rate = FMath::Clamp(Speed / 600.f, 0.6f, 1.3f);
	}
	CurrentTime += DeltaSeconds * Rate;
	PreviousTime += DeltaSeconds * Rate;
	BlendAlpha = FMath::Min(1.f, BlendAlpha + DeltaSeconds / LocoBlendTime);

	// Crouch: smooth toward the replicated crouch state.
	Crouch = FMath::FInterpTo(Crouch, Char->bIsCrouched ? 1.f : 0.f, DeltaSeconds, 10.f);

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
}

void FFPSBodyAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	const UFPSBodyAnimInstance* I = CastChecked<UFPSBodyAnimInstance>(InAnimInstance);
	Current = I->Current;
	Previous = I->Previous;
	Fire = I->FireAnim;
	CurrentTime = I->CurrentTime;
	PreviousTime = I->PreviousTime;
	BlendAlpha = I->BlendAlpha;
	FireTime = I->FireTime;
	const float FireLength = Fire ? Fire->GetPlayLength() : 0.f;
	FireWeight = FireLength > 0.f ? FMath::Clamp((FireLength - I->FireTime) / 0.15f, 0.f, 1.f) : 0.f;
	Crouch = I->Crouch * I->CrouchDepth;
	Reload = I->ReloadAnim;
	ReloadTime = I->ReloadTime;
	const float ReloadLength = Reload ? Reload->GetPlayLength() : 0.f;
	ReloadWeight = ReloadLength > 0.f ? FMath::Clamp(FMath::Min(ReloadTime / 0.15f, (ReloadLength - ReloadTime) / 0.25f), 0.f, 1.f) : 0.f;
	// Recoil: a sharp kick right after each shot that settles within 0.12 s.
	Kick = FMath::Clamp(1.f - I->FireTime / 0.12f, 0.f, 1.f);
}

bool FFPSBodyAnimProxy::Evaluate(FPoseContext& Output)
{
	if (!Current)
	{
		Output.ResetToRefPose();
		return true;
	}
	SampleSequence(Current, CurrentTime, Output);

	// Cross-fade from the previous clip.
	if (Previous && BlendAlpha < 1.f)
	{
		FPoseContext PrevPose(Output);
		SampleSequence(Previous, PreviousTime, PrevPose);
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			Output.Pose[B].BlendWith(PrevPose.Pose[B], 1.f - BlendAlpha);
		}
	}

	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	const int32 NumBones = Output.Pose.GetNumBones();

	// Upper-body layers on spine_01 and everything above it: fire clip, reload clip, recoil kick.
	const FCompactPoseBoneIndex Spine = FindBone(Bones, TEXT("spine_01"));
	if (Spine.IsValid() && ((Fire && FireWeight > 0.f) || (Reload && ReloadWeight > 0.f)))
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

	// Crouch: drop the hips, then bend each leg with two-bone IK so the feet stay where the clip put them.
	const FCompactPoseBoneIndex Pelvis = FindBone(Bones, TEXT("pelvis"));
	const TCHAR* LegBones[2][3] = { { TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l") }, { TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r") } };
	if (Crouch > 0.5f && Pelvis.IsValid())
	{
		TArray<FTransform> CS;
		CS.SetNum(NumBones);
		auto BuildComponentSpace = [&]()
		{
			for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
			{
				const FCompactPoseBoneIndex Parent = Bones.GetParentBoneIndex(B);
				CS[B.GetInt()] = Parent.IsValid() ? Output.Pose[B] * CS[Parent.GetInt()] : Output.Pose[B];
			}
		};
		BuildComponentSpace();

		FTransform FootTargets[2];
		FCompactPoseBoneIndex Leg[2][3];
		bool bLegsValid = true;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 j = 0; j < 3; ++j)
			{
				Leg[Side][j] = FindBone(Bones, LegBones[Side][j]);
				bLegsValid &= Leg[Side][j].IsValid();
			}
			if (bLegsValid)
			{
				FootTargets[Side] = CS[Leg[Side][2].GetInt()];
			}
		}
		if (bLegsValid)
		{
			// Mesh space: +Z up, +Y is the way the character faces.
			FTransform NewPelvis = CS[Pelvis.GetInt()];
			NewPelvis.AddToTranslation(FVector(0.f, -0.2f * Crouch, -Crouch));
			const FCompactPoseBoneIndex PelvisParent = Bones.GetParentBoneIndex(Pelvis);
			Output.Pose[Pelvis] = PelvisParent.IsValid() ? NewPelvis.GetRelativeTransform(CS[PelvisParent.GetInt()]) : NewPelvis;
			BuildComponentSpace();

			// Lean the upper body forward over the bent knees.
			const FCompactPoseBoneIndex LeanBone = FindBone(Bones, TEXT("spine_01"));
			if (LeanBone.IsValid())
			{
				const float LeanDeg = 12.f * FMath::Clamp(Crouch / 40.f, 0.f, 1.f);
				FTransform LeanCS = CS[LeanBone.GetInt()];
				LeanCS.SetRotation(FQuat(FVector::XAxisVector, FMath::DegreesToRadians(LeanDeg)) * LeanCS.GetRotation());
				const FCompactPoseBoneIndex LeanParent = Bones.GetParentBoneIndex(LeanBone);
				Output.Pose[LeanBone] = LeanCS.GetRelativeTransform(CS[LeanParent.GetInt()]);
				BuildComponentSpace();
			}

			for (int32 Side = 0; Side < 2; ++Side)
			{
				const FCompactPoseBoneIndex Thigh = Leg[Side][0], Calf = Leg[Side][1], Foot = Leg[Side][2];
				FTransform T = CS[Thigh.GetInt()], C = CS[Calf.GetInt()], F = CS[Foot.GetInt()];
				const FVector KneeTarget = C.GetLocation() + FVector(0.f, 80.f, 0.f);
				AnimationCore::SolveTwoBoneIK(T, C, F, KneeTarget, FootTargets[Side].GetLocation(), false, 1.0, 1.0);
				F.SetRotation(FootTargets[Side].GetRotation());
				const FCompactPoseBoneIndex ThighParent = Bones.GetParentBoneIndex(Thigh);
				Output.Pose[Thigh] = T.GetRelativeTransform(CS[ThighParent.GetInt()]);
				Output.Pose[Calf] = C.GetRelativeTransform(T);
				Output.Pose[Foot] = F.GetRelativeTransform(C);
			}
		}
	}
	return true;
}
