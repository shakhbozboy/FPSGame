#include "FPSTargetDummy.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

AFPSTargetDummy::AFPSTargetDummy()
{
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	Tags.Add(TEXT("Target"));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	auto MakePart = [this](const TCHAR* Name, UStaticMesh* Mesh, const FVector& Location, const FVector& Scale, const TCHAR* Tag)
	{
		UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Part->SetupAttachment(Root);
		Part->SetStaticMesh(Mesh);
		Part->SetRelativeLocation(Location);
		Part->SetRelativeScale3D(Scale);
		Part->SetCollisionProfileName(TEXT("BlockAll"));
		if (Tag)
		{
			Part->ComponentTags.Add(Tag);
		}
		return Part;
	};
	// Feet at the actor origin; about 1.75 m tall.
	Legs = MakePart(TEXT("Legs"), Cube.Object, FVector(0.f, 0.f, 42.f), FVector(0.3f, 0.35f, 0.84f), TEXT("Legs"));
	Body = MakePart(TEXT("Body"), Cube.Object, FVector(0.f, 0.f, 117.f), FVector(0.3f, 0.45f, 0.66f), nullptr);
	Head = MakePart(TEXT("Head"), Sphere.Object, FVector(0.f, 0.f, 163.f), FVector(0.24f), TEXT("Head"));
}

float AFPSTargetDummy::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (Health <= 0.f)
	{
		return 0.f;
	}
	Health -= DamageAmount;
	UE_LOG(LogTemp, Warning, TEXT("[DUMMY] took %.1f, health %.1f%s"), DamageAmount, FMath::Max(Health, 0.f), Health <= 0.f ? TEXT(" KILLED") : TEXT(""));
	if (Health <= 0.f)
	{
		SetActorHiddenInGame(true);
		SetActorEnableCollision(false);
		GetWorldTimerManager().SetTimer(TimerHandle_Reset, this, &AFPSTargetDummy::ResetDummy, 1.5f, false);
	}
	return DamageAmount;
}

void AFPSTargetDummy::ResetDummy()
{
	Health = 100.f;
	SetActorHiddenInGame(false);
	SetActorEnableCollision(true);
}
