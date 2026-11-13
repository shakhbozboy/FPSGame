#include "FPSHUD.h"
#include "FPSCharacter.h"
#include "FPSWeapon.h"
#include "Engine/Canvas.h"
#include "FPSPlayerState.h"
#include "FPSGameState.h"
#include "EngineUtils.h"
#include "FPSBackendSubsystem.h"
#include "Engine/GameInstance.h"

void AFPSHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas)
	{
		return;
	}

	AFPSCharacter* FPSCharacter = Cast<AFPSCharacter>(GetOwningPawn());
	if (!FPSCharacter)
	{
		return;
	}

	const FVector2D Center(Canvas->ClipX * 0.5f, Canvas->ClipY * 0.5f);
	if (FPSCharacter->IsScoped())
	{
		// Scope: black frame around a round-ish lens plus thin full-length crosshair lines.
		const float R = Canvas->ClipY * 0.48f;
		const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
		DrawRect(Black, 0.f, 0.f, Center.X - R, Canvas->ClipY);
		DrawRect(Black, Center.X + R, 0.f, Canvas->ClipX - (Center.X + R), Canvas->ClipY);
		const int32 Steps = 64;
		for (int32 i = 0; i < Steps; ++i)
		{
			// Fill the corners outside the circle row by row.
			const float Y0 = Center.Y - R + (2.f * R) * i / Steps;
			const float Y1 = Center.Y - R + (2.f * R) * (i + 1) / Steps;
			const float Dy = FMath::Max(FMath::Abs(Y0 - Center.Y), FMath::Abs(Y1 - Center.Y));
			const float HalfW = FMath::Sqrt(FMath::Max(R * R - Dy * Dy, 0.f));
			DrawRect(Black, Center.X - R, Y0, R - HalfW, Y1 - Y0 + 1.f);
			DrawRect(Black, Center.X + HalfW, Y0, R - HalfW, Y1 - Y0 + 1.f);
		}
		DrawRect(Black, 0.f, 0.f, Canvas->ClipX, Center.Y - R);
		DrawRect(Black, 0.f, Center.Y + R, Canvas->ClipX, Canvas->ClipY - (Center.Y + R));
		// Soft dark edge inside the lens.
		for (int32 Ring = 0; Ring < 6; ++Ring)
		{
			const float Inner = R * (0.80f + 0.035f * Ring);
			const FLinearColor Shade(0.f, 0.f, 0.f, 0.12f);
			for (int32 i = 0; i < Steps; ++i)
			{
				const float Y0 = Center.Y - R + (2.f * R) * i / Steps;
				const float Y1 = Center.Y - R + (2.f * R) * (i + 1) / Steps;
				const float Dy = FMath::Max(FMath::Abs(Y0 - Center.Y), FMath::Abs(Y1 - Center.Y));
				const float Outer = FMath::Sqrt(FMath::Max(R * R - Dy * Dy, 0.f));
				const float In = FMath::Sqrt(FMath::Max(Inner * Inner - Dy * Dy, 0.f));
				if (Outer > In)
				{
					DrawRect(Shade, Center.X - Outer, Y0, Outer - In, Y1 - Y0);
					DrawRect(Shade, Center.X + In, Y0, Outer - In, Y1 - Y0);
				}
			}
		}
		// Thin crosshair with a small gap and a centre dot.
		const float Gap = 6.f;
		DrawLine(Center.X - R, Center.Y, Center.X - Gap, Center.Y, Black, 1.5f);
		DrawLine(Center.X + Gap, Center.Y, Center.X + R, Center.Y, Black, 1.5f);
		DrawLine(Center.X, Center.Y - R, Center.X, Center.Y - Gap, Black, 1.5f);
		DrawLine(Center.X, Center.Y + Gap, Center.X, Center.Y + R, Black, 1.5f);
		DrawRect(Black, Center.X - 1.f, Center.Y - 1.f, 2.f, 2.f);
	}
	else
	{
	float Gap = 4.f;
	if (const AFPSWeapon* Weapon = FPSCharacter->GetCurrentWeapon())
	{
		// Convert the spread cone angle to screen pixels so the gap shows where bullets can land.
		const float HalfFOVRad = FMath::DegreesToRadians(FPSCharacter->GetCameraFOV() * 0.5f);
		const float PixelsPerTan = (Canvas->ClipX * 0.5f) / FMath::Tan(HalfFOVRad);
		Gap += PixelsPerTan * FMath::Tan(FMath::DegreesToRadians(Weapon->GetCurrentSpread()));
	}
	Gap = FMath::Min(Gap, 120.f);

	const float Length = 7.f;
	const FLinearColor CrosshairColor(0.2f, 1.f, 0.2f);
	const FLinearColor OutlineColor(0.f, 0.f, 0.f, 0.8f);
	auto DrawArm = [&](const FVector2D& Dir)
	{
		const FVector2D Start = Center + Dir * Gap;
		const FVector2D End = Center + Dir * (Gap + Length);
		DrawLine(Start.X - Dir.X, Start.Y - Dir.Y, End.X + Dir.X, End.Y + Dir.Y, OutlineColor, 4.f);
		DrawLine(Start.X, Start.Y, End.X, End.Y, CrosshairColor, 2.f);
	};
	DrawArm(FVector2D(1.f, 0.f));
	DrawArm(FVector2D(-1.f, 0.f));
	DrawArm(FVector2D(0.f, 1.f));
	DrawArm(FVector2D(0.f, -1.f));
	}

	if (FPSCharacter->GetHitMarkerAge() < 0.25f)
	{
		// Hitmarker: white X, red for a headshot.
		const FLinearColor MarkerColor = FPSCharacter->WasHitMarkerHeadshot() ? FLinearColor(1.f, 0.15f, 0.1f) : FLinearColor::White;
		for (const FVector2D& Dir : { FVector2D(1.f, 1.f), FVector2D(1.f, -1.f), FVector2D(-1.f, 1.f), FVector2D(-1.f, -1.f) })
		{
			DrawLine(Center.X + Dir.X * 6.f, Center.Y + Dir.Y * 6.f, Center.X + Dir.X * 14.f, Center.Y + Dir.Y * 14.f, MarkerColor, 2.f);
		}
	}

	// Team, score and K/D at the top; green names over teammates.
	const AFPSPlayerState* MyPS = FPSCharacter->GetPlayerState<AFPSPlayerState>();
	const AFPSGameState* GS = GetWorld()->GetGameState<AFPSGameState>();
	if (MyPS && GS && MyPS->Team >= 0)
	{
		const FString Top = FString::Printf(TEXT("You: Team %s    A %d - %d B    K %d / D %d"),
			MyPS->Team == 0 ? TEXT("A") : TEXT("B"), GS->TeamAScore, GS->TeamBScore, MyPS->Kills, MyPS->Deaths);
		DrawText(Top, MyPS->Team == 0 ? FLinearColor(0.4f, 0.7f, 1.f) : FLinearColor(1.f, 0.6f, 0.3f), Canvas->ClipX * 0.5f - 220.f, 20.f, nullptr, 1.4f);

		// Player under the crosshair: name and HP above the head, blue for a teammate, red for an enemy.
		const AFPSCharacter* Aimed = nullptr;
		if (PlayerOwner)
		{
			FVector ViewLocation;
			FRotator ViewRotation;
			PlayerOwner->GetPlayerViewPoint(ViewLocation, ViewRotation);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(AimLabel), false, FPSCharacter);
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, ViewLocation, ViewLocation + ViewRotation.Vector() * 10000.f, ECC_Visibility, Params))
			{
				Aimed = Cast<AFPSCharacter>(Hit.GetActor());
			}
		}
		const AFPSPlayerState* AimedPS = Aimed ? Aimed->GetPlayerState<AFPSPlayerState>() : nullptr;
		if (AimedPS && !Aimed->IsDead())
		{
			const FVector Screen = Project(Aimed->GetActorLocation() + FVector(0.f, 0.f, 115.f));
			if (Screen.Z > 0.f)
			{
				const bool bTeammate = AimedPS->Team == MyPS->Team;
				const FLinearColor Color = bTeammate ? FLinearColor(0.25f, 0.55f, 1.f) : FLinearColor(1.f, 0.2f, 0.2f);
				const FString Label = FString::Printf(TEXT("%s  %.0f HP"), *AimedPS->GetPlayerName(), Aimed->GetCurrentHealth());
				float W = 0.f, H = 0.f;
				GetTextSize(Label, W, H, nullptr, 1.2f);
				DrawText(Label, FLinearColor(0.f, 0.f, 0.f, 0.8f), Screen.X - W * 0.5f + 1.f, Screen.Y - H + 1.f, nullptr, 1.2f);
				DrawText(Label, Color, Screen.X - W * 0.5f, Screen.Y - H, nullptr, 1.2f);
			}
		}

		for (TActorIterator<AFPSCharacter> It(GetWorld()); It; ++It)
		{
			const AFPSPlayerState* OtherPS = It->GetPlayerState<AFPSPlayerState>();
			if (*It == FPSCharacter || *It == Aimed || !OtherPS || OtherPS->Team != MyPS->Team)
			{
				continue;
			}
			const FVector Screen = Project(It->GetActorLocation() + FVector(0.f, 0.f, 110.f));
			if (Screen.Z > 0.f)
			{
				DrawText(OtherPS->GetPlayerName(), FLinearColor(0.3f, 1.f, 0.3f), Screen.X - 30.f, Screen.Y, nullptr, 1.1f);
			}
		}
	}

	if (const UFPSBackendSubsystem* Backend = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFPSBackendSubsystem>() : nullptr)
	{
		float Y = 70.f;
		for (const FString& Line : Backend->GetStatusLines())
		{
			DrawText(Line, FLinearColor(1.f, 0.9f, 0.4f), 40.f, Y, nullptr, 1.2f);
			Y += 24.f;
		}
	}

	FString HealthText = FString::Printf(TEXT("Health: %.0f / %.0f"), FPSCharacter->GetCurrentHealth(), FPSCharacter->GetMaxHealth());
	DrawText(HealthText, FLinearColor::Green, 40.f, Canvas->ClipY - 80.f, nullptr, 1.5f);

	if (AFPSWeapon* Weapon = FPSCharacter->GetCurrentWeapon())
	{
		FString AmmoText = Weapon->IsReloading()
			? TEXT("Reloading...")
			: FString::Printf(TEXT("Ammo: %d / %d"), Weapon->GetCurrentAmmo(), Weapon->UsesReserveAmmo() ? Weapon->GetReserveAmmo() : Weapon->GetMaxAmmo());
		if (!Weapon->IsMelee())
		{
			DrawText(AmmoText, FLinearColor::Yellow, 40.f, Canvas->ClipY - 50.f, nullptr, 1.5f);
		}
		DrawText(Weapon->GetWeaponName().ToString(), FLinearColor::White, 40.f, Canvas->ClipY - 110.f, nullptr, 1.5f);
	}
}
