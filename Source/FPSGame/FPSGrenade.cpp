#include "FPSGrenade.h"
#include "FPSLocalView.h"
#include "FPSSound.h"
#include "FPSExplosionFX.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/StaticMesh.h"
#include "TimerManager.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

AFPSGrenade::AFPSGrenade()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	SetReplicatingMovement(true);

	Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	Collision->InitSphereRadius(4.f);
	Collision->SetCollisionProfileName(TEXT("BlockAllDynamic"));
	Collision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	RootComponent = Collision;

	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Collision);
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// Grenade mesh pivot is at its base; centre it on the collision sphere.
	Body->SetRelativeLocation(FVector(0.f, 0.f, -5.7f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	Flash = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Flash"));
	Flash->SetupAttachment(Collision);
	Flash->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Flash->SetCastShadow(false);
	Flash->SetHiddenInGame(true);
	if (Sphere.Succeeded())
	{
		Flash->SetStaticMesh(Sphere.Object);
	}

	FlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("FlashLight"));
	FlashLight->SetupAttachment(Collision);
	FlashLight->SetIntensity(0.f);
	FlashLight->SetLightColor(FLinearColor(1.f, 0.6f, 0.25f));
	FlashLight->SetAttenuationRadius(800.f);
	FlashLight->SetCastShadows(false);

	Movement = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("Movement"));
	Movement->UpdatedComponent = Collision;
	Movement->bShouldBounce = true;
	Movement->Bounciness = 0.35f;
	Movement->Friction = 0.4f;
	Movement->bRotationFollowsVelocity = false;
	Movement->ProjectileGravityScale = 1.f;
	Movement->bAutoActivate = false;
	Movement->bForceSubStepping = true;
	Movement->MaxSimulationTimeStep = 0.016f;
	Movement->OnProjectileBounce.AddDynamic(this, &AFPSGrenade::OnBounce);
}

void AFPSGrenade::Launch(UStaticMesh* Mesh, const FVector& Velocity, float InFuseTime, float InDamage, float InRadius,
	AController* InInstigator, USoundBase* InSound, UMaterialInterface* FlashMaterial,
	float GravityScale, float Bounciness, float Friction)
{
	Movement->ProjectileGravityScale = GravityScale;
	Movement->Bounciness = Bounciness;
	Movement->Friction = Friction;
	Spin = FRotator(FMath::FRandRange(-500.f, -250.f), FMath::FRandRange(-120.f, 120.f), FMath::FRandRange(-200.f, 200.f));
	ReplicatedMesh = Mesh;
	ReplicatedFlashMaterial = FlashMaterial;
	OnRep_Visuals();
	Damage = InDamage;
	Radius = InRadius;
	InstigatorController = InInstigator;
	ExplosionSound = InSound;
	if (AActor* OwnerActor = GetOwner())
	{
		Collision->IgnoreActorWhenMoving(OwnerActor, true);
	}
	Movement->Velocity = Velocity;
	Movement->Activate();
	GetWorldTimerManager().SetTimer(TimerHandle_Fuse, this, &AFPSGrenade::Explode, FMath::Max(InFuseTime, 0.1f), false);
}

void AFPSGrenade::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AFPSGrenade, ReplicatedMesh);
	DOREPLIFETIME(AFPSGrenade, ReplicatedFlashMaterial);
	DOREPLIFETIME(AFPSGrenade, ExplosionSound);
}

void AFPSGrenade::OnRep_Visuals()
{
	Body->SetStaticMesh(ReplicatedMesh);
	if (ReplicatedFlashMaterial)
	{
		Flash->SetMaterial(0, ReplicatedFlashMaterial);
	}
}

void AFPSGrenade::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Body->AddLocalRotation(Spin * DeltaSeconds);
}

void AFPSGrenade::OnBounce(const FHitResult& ImpactResult, const FVector& ImpactVelocity)
{
	UE_LOG(LogTemp, Warning, TEXT("[GRENADE] bounce on %s speed %.0f normal %s"), *GetNameSafe(ImpactResult.GetActor()), ImpactVelocity.Size(), *ImpactResult.ImpactNormal.ToString());
	Spin = Spin * 0.55f + FRotator(FMath::FRandRange(-90.f, 90.f), FMath::FRandRange(-90.f, 90.f), FMath::FRandRange(-90.f, 90.f));
}

void AFPSGrenade::Explode()
{
	UE_LOG(LogTemp, Warning, TEXT("[GRENADE] explode at %s velocity %s"), *GetActorLocation().ToString(), *Movement->Velocity.ToString());
	Movement->StopMovementImmediately();
	Movement->Deactivate();

	const FVector Center = GetActorLocation() + FVector(0.f, 0.f, 10.f);
	FPSNoise::Report(this, Center, 1.5f, FPSNoise::Explosion);
	UGameplayStatics::ApplyRadialDamageWithFalloff(this, Damage, 1.f, Center, Radius * 0.25f, Radius, 1.f,
		UDamageType::StaticClass(), TArray<AActor*>(), this, InstigatorController.Get(), ECC_Visibility);
	MulticastExplodeFX();
	SetLifeSpan(0.6f);
}

void AFPSGrenade::MulticastExplodeFX_Implementation()
{
	Spin = FRotator::ZeroRotator;
	Body->SetHiddenInGame(true);
	if (!ExplosionSound)
	{
		// Fallback in case the reference has not replicated yet.
		ExplosionSound = LoadObject<USoundBase>(nullptr, TEXT("/Game/Audio/Weapons/Grenade_Explode.Grenade_Explode"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	if (ExplosionSound)
	{
		// Real explosion recording: normal pitch, loud up close and heard far away.
		UGameplayStatics::PlaySoundAtLocation(this, ExplosionSound, GetActorLocation(), FRotator::ZeroRotator, 1.5f, 1.f, 0.f, FPSGetAttenuation(1000.f, 8000.f));
	}
	// Layered explosion effect (flash, fireball, smoke, sparks, shockwave, scorch, camera shake).
	AFPSExplosionFX::SpawnExplosion(GetWorld(), GetActorLocation() + FVector(0.f, 0.f, 10.f), Radius);
}

void AFPSGrenade::UpdateFlash()
{
	const float Duration = 0.4f;
	const float Alpha = (GetWorld()->TimeSeconds - ExplodeTime) / Duration;
	if (Alpha >= 1.f)
	{
		GetWorldTimerManager().ClearTimer(TimerHandle_Flash);
		Flash->SetHiddenInGame(true);
		FlashLight->SetIntensity(0.f);
		return;
	}
	// Fireball grows quickly and fades.
	Flash->SetWorldScale3D(FVector(FMath::Lerp(0.5f, 4.f, FMath::Sqrt(Alpha))));
	FlashLight->SetIntensity(FMath::Lerp(60000.f, 0.f, Alpha));
}
