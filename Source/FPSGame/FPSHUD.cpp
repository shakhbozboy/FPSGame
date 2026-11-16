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
		DrawMatchInfo(GS, MyPS);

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

	if (bShowScoreboard && GS && MyPS)
	{
		DrawScoreboard(GS, MyPS);
	}

	// Weapon name, health, ammo and the grenade arc are drawn by UFPSWeaponHUDWidget (UMG).
}

namespace
{
	const FLinearColor TeamColors[2] = { FLinearColor(0.35f, 0.65f, 1.f), FLinearColor(1.f, 0.55f, 0.25f) };
	const TCHAR* TeamNames[2] = { TEXT("TEAM A"), TEXT("TEAM B") };
}

void AFPSHUD::DrawCentered(const FString& Text, const FLinearColor& Color, float X, float Y, float Scale)
{
	float W = 0.f, H = 0.f;
	GetTextSize(Text, W, H, nullptr, Scale);
	DrawText(Text, FLinearColor(0.f, 0.f, 0.f, 0.85f), X - W * 0.5f + 2.f, Y + 2.f, nullptr, Scale);
	DrawText(Text, Color, X - W * 0.5f, Y, nullptr, Scale);
}

void AFPSHUD::DrawMatchInfo(const AFPSGameState* GS, const AFPSPlayerState* MyPS)
{
	const float CX = Canvas->ClipX * 0.5f;
	const float Now = GS->GetServerWorldTimeSeconds();

	// Top centre: [A rounds]  clock  [B rounds], your team underlined by its colour.
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f), CX - 150.f, 10.f, 300.f, 44.f);
	DrawRect(TeamColors[MyPS->Team], MyPS->Team == 0 ? CX - 150.f : CX + 70.f, 52.f, 80.f, 3.f);
	DrawCentered(FString::FromInt(GS->TeamARounds), TeamColors[0], CX - 110.f, 14.f, 2.2f);
	DrawCentered(FString::FromInt(GS->TeamBRounds), TeamColors[1], CX + 110.f, 14.f, 2.2f);
	const bool bBreak = GS->RoundWinner >= 0;
	const int32 Left = FMath::Max(0, FMath::CeilToInt((bBreak ? GS->NextRoundAt : GS->RoundEndsAt) - Now));
	const FString Clock = FString::Printf(TEXT("%d:%02d"), Left / 60, Left % 60);
	DrawCentered(Clock, bBreak || Left > 10 ? FLinearColor::White : FLinearColor(1.f, 0.3f, 0.3f), CX, 14.f, 1.8f);
	DrawCentered(FString::Printf(TEXT("Round %d  -  first to %d"), GS->RoundNumber, GS->RoundsToWin), FLinearColor(0.8f, 0.8f, 0.8f), CX, 58.f, 1.f);

	// Result banner during the break between rounds.
	if (bBreak)
	{
		const float Y = Canvas->ClipY * 0.28f;
		FString Title;
		FLinearColor Color = FLinearColor::White;
		if (GS->MatchWinner >= 0)
		{
			Title = FString::Printf(TEXT("%s WINS THE MATCH"), TeamNames[GS->MatchWinner]);
			Color = TeamColors[GS->MatchWinner];
		}
		else if (GS->RoundWinner <= 1)
		{
			Title = FString::Printf(TEXT("%s WINS THE ROUND"), TeamNames[GS->RoundWinner]);
			Color = TeamColors[GS->RoundWinner];
		}
		else
		{
			Title = TEXT("ROUND DRAW");
		}
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), 0.f, Y - 12.f, Canvas->ClipX, 96.f);
		DrawCentered(Title, Color, CX, Y, 2.6f);
		const FString Sub = GS->MatchWinner >= 0
			? FString::Printf(TEXT("%d - %d   -   new match in %d"), GS->TeamARounds, GS->TeamBRounds, Left)
			: FString::Printf(TEXT("Next round in %d"), Left);
		DrawCentered(Sub, FLinearColor(0.9f, 0.9f, 0.9f), CX, Y + 52.f, 1.3f);
	}
}

void AFPSHUD::DrawScoreboard(const AFPSGameState* GS, const AFPSPlayerState* MyPS)
{
	// Two columns, one per team, sorted by kills.
	TArray<const AFPSPlayerState*> Teams[2];
	for (const APlayerState* P : GS->PlayerArray)
	{
		const AFPSPlayerState* PS = Cast<AFPSPlayerState>(P);
		if (PS && PS->Team >= 0 && PS->Team <= 1)
		{
			Teams[PS->Team].Add(PS);
		}
	}
	const float W = FMath::Min(Canvas->ClipX - 40.f, 900.f);
	const float X0 = (Canvas->ClipX - W) * 0.5f;
	const float Y0 = Canvas->ClipY * 0.18f;
	const float ColW = W * 0.5f;
	const float RowH = 26.f;
	const int32 Rows = FMath::Max(Teams[0].Num(), Teams[1].Num());
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.7f), X0, Y0, W, 86.f + Rows * RowH);
	for (int32 T = 0; T < 2; ++T)
	{
		Teams[T].Sort([](const AFPSPlayerState& A, const AFPSPlayerState& B) { return A.Kills != B.Kills ? A.Kills > B.Kills : A.Deaths < B.Deaths; });
		const float X = X0 + T * ColW + 16.f;
		DrawText(FString::Printf(TEXT("%s   %d rounds   %d kills"), TeamNames[T], T == 0 ? GS->TeamARounds : GS->TeamBRounds, T == 0 ? GS->TeamAScore : GS->TeamBScore),
			TeamColors[T], X, Y0 + 12.f, nullptr, 1.3f);
		DrawText(TEXT("Player"), FLinearColor(0.6f, 0.6f, 0.6f), X, Y0 + 50.f, nullptr, 1.f);
		DrawText(TEXT("K"), FLinearColor(0.6f, 0.6f, 0.6f), X + ColW - 150.f, Y0 + 50.f, nullptr, 1.f);
		DrawText(TEXT("D"), FLinearColor(0.6f, 0.6f, 0.6f), X + ColW - 105.f, Y0 + 50.f, nullptr, 1.f);
		DrawText(TEXT("Ping"), FLinearColor(0.6f, 0.6f, 0.6f), X + ColW - 70.f, Y0 + 50.f, nullptr, 1.f);
		for (int32 i = 0; i < Teams[T].Num(); ++i)
		{
			const AFPSPlayerState* PS = Teams[T][i];
			const float Y = Y0 + 76.f + i * RowH;
			const AFPSCharacter* Char = Cast<AFPSCharacter>(PS->GetPawn());
			const bool bDead = !Char || Char->IsDead();
			if (PS == MyPS)
			{
				DrawRect(FLinearColor(1.f, 1.f, 1.f, 0.08f), X - 8.f, Y - 2.f, ColW - 16.f, RowH);
			}
			const FLinearColor C = bDead ? FLinearColor(0.5f, 0.5f, 0.5f) : FLinearColor::White;
			DrawText(PS->GetPlayerName() + (bDead ? TEXT("  (dead)") : TEXT("")), C, X, Y, nullptr, 1.1f);
			DrawText(FString::FromInt(PS->Kills), C, X + ColW - 150.f, Y, nullptr, 1.1f);
			DrawText(FString::FromInt(PS->Deaths), C, X + ColW - 105.f, Y, nullptr, 1.1f);
			DrawText(PS->IsABot() ? TEXT("BOT") : FString::FromInt(FMath::RoundToInt(PS->GetPingInMilliseconds())), C, X + ColW - 70.f, Y, nullptr, 1.1f);
		}
	}
}
