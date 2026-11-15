#include "FPSHUD.h"
#include "FPSWeaponHUDWidget.h"
#include "Blueprint/UserWidget.h"
#include "FPSCharacter.h"
#include "FPSWeapon.h"
#include "Engine/Canvas.h"
#include "FPSPlayerState.h"
#include "FPSGameState.h"
#include "EngineUtils.h"
#include "FPSBackendSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"

UTexture2D* AFPSHUD::GetScopeMask()
{
	if (ScopeMask)
	{
		return ScopeMask;
	}
	// Alpha mask: 0 in the middle of the lens, easing to dark towards the rim, 1 outside the circle.
	const int32 N = 1024;
	UTexture2D* Tex = UTexture2D::CreateTransient(N, N, PF_B8G8R8A8);
	if (!Tex)
	{
		return nullptr;
	}
	Tex->Filter = TF_Bilinear;
	Tex->AddressX = TA_Clamp;
	Tex->AddressY = TA_Clamp;
	Tex->SRGB = false;
	Tex->NeverStream = true;

	FTexture2DMipMap& Mip = Tex->GetPlatformData()->Mips[0];
	FColor* Pixels = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	const float Half = N * 0.5f;
	const float EdgePx = 1.5f; // anti-aliased circle edge, in texels
	for (int32 Y = 0; Y < N; ++Y)
	{
		for (int32 X = 0; X < N; ++X)
		{
			const float Dx = (X + 0.5f - Half) / Half;
			const float Dy = (Y + 0.5f - Half) / Half;
			const float D = FMath::Sqrt(Dx * Dx + Dy * Dy); // 0 centre, 1 rim
			// Rim shading: a thin band over the outer 6% of the radius, rising smoothly to ~85% dark.
			const float T = FMath::Clamp((D - 0.94f) / 0.06f, 0.f, 1.f);
			float Alpha = 0.85f * T * T * (3.f - 2.f * T);
			// Hard black outside the circle with a soft 1-2 texel edge.
			const float Outside = FMath::Clamp((D - 1.f) * Half / EdgePx + 0.5f, 0.f, 1.f);
			Alpha = FMath::Lerp(Alpha, 1.f, Outside);
			Pixels[Y * N + X] = FColor(0, 0, 0, (uint8)FMath::RoundToInt(Alpha * 255.f));
		}
	}
	Mip.BulkData.Unlock();
	Tex->UpdateResource();
	ScopeMask = Tex;
	return ScopeMask;
}

void AFPSHUD::BeginPlay()
{
	Super::BeginPlay();
	APlayerController* PC = GetOwningPlayerController();
	if (PC && PC->IsLocalController())
	{
		TSubclassOf<UFPSWeaponHUDWidget> Class = WeaponWidgetClass ? WeaponWidgetClass : TSubclassOf<UFPSWeaponHUDWidget>(UFPSWeaponHUDWidget::StaticClass());
		WeaponWidget = CreateWidget<UFPSWeaponHUDWidget>(PC, Class);
		if (WeaponWidget)
		{
			WeaponWidget->AddToViewport();
			WeaponWidget->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

void AFPSHUD::DrawHUD()
{
	Super::DrawHUD();
	if (WeaponWidget)
	{
		// Same rule as the Canvas HUD: only while controlling a character (hidden in the main menu).
		const bool bShow = Cast<AFPSCharacter>(GetOwningPawn()) != nullptr;
		const ESlateVisibility Wanted = bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
		if (WeaponWidget->GetVisibility() != Wanted)
		{
			WeaponWidget->SetVisibility(Wanted);
		}
	}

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
		// Sniper scope: large round lens slightly taller than the screen (clipped top and bottom),
		// solid black outside, a smooth dark falloff at the rim (one gradient texture, no banding),
		// and hairline crosshairs spanning the whole lens with no gap or centre dot.
		const float R = Canvas->ClipY * 0.56f;
		const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
		const float Top = FMath::Max(Center.Y - R, 0.f);
		const float Bottom = FMath::Min(Center.Y + R, Canvas->ClipY);

		// Solid black left and right of the lens square; the texture covers the square itself.
		DrawRect(Black, 0.f, 0.f, Center.X - R + 1.f, Canvas->ClipY);
		DrawRect(Black, Center.X + R - 1.f, 0.f, Canvas->ClipX - (Center.X + R) + 1.f, Canvas->ClipY);
		if (UTexture2D* Mask = GetScopeMask())
		{
			DrawTexture(Mask, Center.X - R, Center.Y - R, 2.f * R, 2.f * R, 0.f, 0.f, 1.f, 1.f, FLinearColor::White, BLEND_Translucent);
		}

		// Crosshair across the full lens: 1 px hairline in the middle, thicker towards the rim.
		const float Inner = R * 0.3f;   // half-length of the thin centre part
		const float Thin = 1.f;
		const float Thick = 3.f;
		// Thin centre.
		DrawRect(Black, Center.X - Inner, Center.Y - Thin * 0.5f, 2.f * Inner, Thin);
		DrawRect(Black, Center.X - Thin * 0.5f, Center.Y - Inner, Thin, 2.f * Inner);
		// Thick outer arms.
		DrawRect(Black, Center.X - R, Center.Y - Thick * 0.5f, R - Inner, Thick);
		DrawRect(Black, Center.X + Inner, Center.Y - Thick * 0.5f, R - Inner, Thick);
		DrawRect(Black, Center.X - Thick * 0.5f, Top, Thick, (Center.Y - Inner) - Top);
		DrawRect(Black, Center.X - Thick * 0.5f, Center.Y + Inner, Thick, Bottom - (Center.Y + Inner));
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
	// CS2 style: no crosshair on a sniper unless scoped.
	const AFPSWeapon* HeldWeapon = FPSCharacter->GetCurrentWeapon();
	const bool bHideCrosshair = HeldWeapon && HeldWeapon->IsBoltAction();
	auto DrawArm = [&](const FVector2D& Dir)
	{
		if (bHideCrosshair) { return; }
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

	// Red half-circle arcs around the crosshair pointing to where recent damage came from.
	{
		const float Now = GetWorld()->GetTimeSeconds();
		const FRotator ViewRot = FPSCharacter->GetControlRotation();
		const float Radius = FMath::Min(Canvas->ClipX, Canvas->ClipY) * 0.16f;
		for (const AFPSCharacter::FDamageIndicator& D : FPSCharacter->GetDamageIndicators())
		{
			const float Age = Now - D.Time;
			if (Age < 0.f || Age > AFPSCharacter::DamageIndicatorDuration)
			{
				continue;
			}
			// Angle of the source relative to where we look, flattened to the ground plane.
			const FVector ToSource = (D.Source - FPSCharacter->GetActorLocation()).GetSafeNormal2D();
			if (ToSource.IsNearlyZero())
			{
				continue;
			}
			const float SourceYaw = FMath::RadiansToDegrees(FMath::Atan2(ToSource.Y, ToSource.X));
			const float RelYaw = FMath::DegreesToRadians(FRotator::NormalizeAxis(SourceYaw - ViewRot.Yaw));
			// Screen: up = in front, right = to the right (positive yaw).
			const float Alpha = 0.85f * FMath::Clamp(1.f - Age / AFPSCharacter::DamageIndicatorDuration, 0.f, 1.f);
			const FLinearColor Red(1.f, 0.05f, 0.05f, Alpha);
			const FLinearColor Shadow(0.f, 0.f, 0.f, Alpha * 0.5f);
			const float HalfArc = FMath::DegreesToRadians(45.f);
			const int32 Segments = 16;
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				for (int32 i = 0; i < Segments; ++i)
				{
					// Thicker in the middle, tapering at both ends of the arc.
					const float T0 = float(i) / Segments, T1 = float(i + 1) / Segments;
					const float A0 = RelYaw - HalfArc + 2.f * HalfArc * T0;
					const float A1 = RelYaw - HalfArc + 2.f * HalfArc * T1;
					const float Taper = FMath::Sin(PI * (T0 + T1) * 0.5f);
					const float Thick = (Pass == 0 ? 2.f : 0.f) + 2.f + 6.f * Taper;
					const FVector2D P0 = Center + FVector2D(FMath::Sin(A0), -FMath::Cos(A0)) * Radius;
					const FVector2D P1 = Center + FVector2D(FMath::Sin(A1), -FMath::Cos(A1)) * Radius;
					DrawLine(P0.X, P0.Y, P1.X, P1.Y, Pass == 0 ? Shadow : Red, Thick);
				}
			}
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

	// Weapon name, health, ammo and the grenade arc are drawn by UFPSWeaponHUDWidget (UMG).
}
