#include "FPSMainMenu.h"
#include "FPSBackendSubsystem.h"
#include "FPSBotSettings.h"
#include "FPSMapList.h"
#include "Misc/Paths.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	TSharedPtr<SFPSMainMenu> GMenu;

	const FLinearColor PanelColor(0.02f, 0.025f, 0.03f, 0.92f);
	const FLinearColor TeamAColor(0.25f, 0.55f, 1.f);
	const FLinearColor TeamBColor(1.f, 0.45f, 0.2f);

	FSlateFontInfo Font(int32 Size, bool bBold = false)
	{
		return FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size);
	}

	FString CleanOption(FString Value)
	{
		// '?', '=' and '#' would break the travel URL.
		for (const TCHAR* Bad : { TEXT("?"), TEXT("="), TEXT("#"), TEXT(" ") })
		{
			Value.ReplaceInline(Bad, TEXT("_"));
		}
		return Value.Left(24);
	}
}

void SFPSMainMenu::Show(APlayerController* InPC)
{
	if (!InPC || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	if (GMenu.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(GMenu.ToSharedRef());
	}
	GMenu = SNew(SFPSMainMenu).OwnerPC(InPC);
	GEngine->GameViewport->AddViewportWidgetContent(GMenu.ToSharedRef(), 100);

	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(GMenu);
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InPC->SetInputMode(Mode);
	InPC->bShowMouseCursor = true;

	if (UFPSBackendSubsystem* B = GMenu->Backend())
	{
		B->RefreshServers();
	}
}

void SFPSMainMenu::Close()
{
	if (GEngine && GEngine->GameViewport && GMenu.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(GMenu.ToSharedRef());
	}
	if (APlayerController* P = PC.Get())
	{
		P->SetInputMode(FInputModeGameOnly());
		P->bShowMouseCursor = false;
	}
	GMenu.Reset();
}

UFPSBackendSubsystem* SFPSMainMenu::Backend() const
{
	const APlayerController* P = PC.Get();
	UGameInstance* GI = P ? P->GetGameInstance() : nullptr;
	return GI ? GI->GetSubsystem<UFPSBackendSubsystem>() : nullptr;
}

FString SFPSMainMenu::TravelOptions() const
{
	FString Options;
	if (Team == 0 || Team == 1)
	{
		Options += FString::Printf(TEXT("?Team=%d"), Team);
	}
	const FString Name = NameBox.IsValid() ? CleanOption(NameBox->GetText().ToString().TrimStartAndEnd()) : FString();
	if (!Name.IsEmpty())
	{
		Options += TEXT("?Name=") + Name;
	}
	return Options;
}

FString SFPSMainMenu::BotOptions() const
{
	return FString::Printf(TEXT("?BotsA=%d?BotsB=%d?BotSkill=%d"), BotCount[0], BotCount[1], BotSkillIndex);
}

void SFPSMainMenu::Construct(const FArguments& InArgs)
{
	PC = InArgs._OwnerPC;

	auto MakeButton = [](const FText& Label, FOnClicked OnClicked, int32 Size = 14)
	{
		return SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(18.f, 8.f))
			.OnClicked(OnClicked)
			[
				SNew(STextBlock).Text(Label).Font(Font(Size, true))
			];
	};

	auto TeamButton = [this](int32 Value, const FText& Label, FLinearColor Color)
	{
		return SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(14.f, 8.f))
			.ButtonColorAndOpacity_Lambda([this, Value, Color]() { return Team == Value ? Color : FLinearColor(0.18f, 0.18f, 0.2f); })
			.OnClicked_Lambda([this, Value]() { Team = Value; return FReply::Handled(); })
			[
				SNew(STextBlock).Text(Label).Font(Font(14, true))
				.ColorAndOpacity_Lambda([this, Value]() { return FSlateColor(Team == Value ? FLinearColor::White : FLinearColor(0.75f, 0.75f, 0.75f)); })
			];
	};

	const int32 MaxBots = GetDefault<UFPSBotSettings>()->MaxPerTeam;
	// "Team A  [-] 2 [+]": number of bots on one team.
	auto BotCounter = [this, MaxBots](int32 TeamIndex, const FText& Label, FLinearColor Color)
	{
		auto Step = [this, TeamIndex, MaxBots](int32 Delta)
		{
			return SNew(SButton)
				.HAlign(HAlign_Center)
				.ContentPadding(FMargin(10.f, 4.f))
				.IsEnabled_Lambda([this, TeamIndex, MaxBots, Delta]() { return Delta < 0 ? BotCount[TeamIndex] > 0 : BotCount[TeamIndex] < MaxBots; })
				.OnClicked_Lambda([this, TeamIndex, MaxBots, Delta]() { BotCount[TeamIndex] = FMath::Clamp(BotCount[TeamIndex] + Delta, 0, MaxBots); return FReply::Handled(); })
				[
					SNew(STextBlock).Text(FText::FromString(Delta < 0 ? TEXT("-") : TEXT("+"))).Font(Font(14, true))
				];
		};
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(STextBlock).Text(Label).Font(Font(13, true)).ColorAndOpacity(Color)
			]
			+ SHorizontalBox::Slot().AutoWidth()[ Step(-1) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)
			[
				SNew(SBox).WidthOverride(18.f).HAlign(HAlign_Center)
				[
					SNew(STextBlock).Text_Lambda([this, TeamIndex]() { return FText::AsNumber(BotCount[TeamIndex]); }).Font(Font(14, true))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()[ Step(+1) ];
	};
	// One button per map in the config list; the highlighted one is what Host opens.
	const TArray<FFPSMapEntry>& MapEntries = GetDefault<UFPSMapList>()->Maps;
	TSharedRef<SHorizontalBox> MapButtons = SNew(SHorizontalBox);
	for (int32 i = 0; i < MapEntries.Num(); ++i)
	{
		MapButtons->AddSlot().FillWidth(1.f).Padding(i == 0 ? 0.f : 4.f, 0.f, i == MapEntries.Num() - 1 ? 0.f : 4.f, 0.f)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(8.f, 6.f))
			.ButtonColorAndOpacity_Lambda([this, i]() { return SelectedMap == i ? FLinearColor(0.2f, 0.55f, 0.85f) : FLinearColor(0.18f, 0.18f, 0.2f); })
			.OnClicked_Lambda([this, i]() { SelectedMap = i; return FReply::Handled(); })
			[
				SNew(STextBlock).Text(FText::FromString(MapEntries[i].Name.IsEmpty() ? FPaths::GetBaseFilename(MapEntries[i].Path) : MapEntries[i].Name)).Font(Font(12, true))
				.ColorAndOpacity_Lambda([this, i]() { return FSlateColor(SelectedMap == i ? FLinearColor::White : FLinearColor(0.75f, 0.75f, 0.75f)); })
			]
		];
	}

	auto SkillButton = [this](int32 Value, const FText& Label)
	{
		return SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(8.f, 6.f))
			.ButtonColorAndOpacity_Lambda([this, Value]() { return BotSkillIndex == Value ? FLinearColor(0.85f, 0.6f, 0.15f) : FLinearColor(0.18f, 0.18f, 0.2f); })
			.OnClicked_Lambda([this, Value]() { BotSkillIndex = Value; return FReply::Handled(); })
			[
				SNew(STextBlock).Text(Label).Font(Font(12, true))
				.ColorAndOpacity_Lambda([this, Value]() { return FSlateColor(BotSkillIndex == Value ? FLinearColor::White : FLinearColor(0.75f, 0.75f, 0.75f)); })
			];
	};

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.45f))
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(620.f)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(PanelColor)
				.Padding(28.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 0, 0, 18)
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("FPS GAME"))).Font(Font(34, true))
					]
					// Name
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
						[
							SNew(SBox).WidthOverride(90.f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Name"))).Font(Font(14)) ]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f)
						[
							SAssignNew(NameBox, SEditableTextBox)
							.Text(FText::FromString(FPlatformProcess::ComputerName()))
							.Font(Font(14))
						]
					]
					// Team
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 18)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
						[
							SNew(SBox).WidthOverride(90.f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Team"))).Font(Font(14)) ]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 6, 0)[ TeamButton(0, FText::FromString(TEXT("Team A")), TeamAColor) ]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6, 0)[ TeamButton(1, FText::FromString(TEXT("Team B")), TeamBColor) ]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6, 0, 0, 0)[ TeamButton(-1, FText::FromString(TEXT("Auto")), FLinearColor(0.35f, 0.65f, 0.35f)) ]
					]
					// Map (used when hosting)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
						[
							SNew(SBox).WidthOverride(90.f)
							[
								SNew(STextBlock).Text(FText::FromString(TEXT("Map"))).Font(Font(14))
								.ToolTipText(FText::FromString(TEXT("The map your game runs on when you host")))
							]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f)[ MapButtons ]
					]
					// CPU players (used when hosting)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
						[
							SNew(SBox).WidthOverride(90.f)
							[
								SNew(STextBlock).Text(FText::FromString(TEXT("CPU players"))).Font(Font(14))
								.ToolTipText(FText::FromString(TEXT("Bots added to each team when you host")))
							]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f)[ BotCounter(0, FText::FromString(TEXT("Team A")), TeamAColor) ]
						+ SHorizontalBox::Slot().FillWidth(1.f)[ BotCounter(1, FText::FromString(TEXT("Team B")), TeamBColor) ]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 18)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
						[
							SNew(SBox).WidthOverride(90.f)[ SNew(STextBlock).Text(FText::FromString(TEXT("Bot skill"))).Font(Font(14)) ]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 4, 0)[ SkillButton(0, FText::FromString(TEXT("Easy"))) ]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(4, 0)[ SkillButton(1, FText::FromString(TEXT("Medium"))) ]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(4, 0)[ SkillButton(2, FText::FromString(TEXT("Hard"))) ]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(4, 0, 0, 0)[ SkillButton(3, FText::FromString(TEXT("Expert"))) ]
					]
					// Servers
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Servers"))).Font(Font(16, true))
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							MakeButton(FText::FromString(TEXT("Refresh")), FOnClicked::CreateSP(this, &SFPSMainMenu::OnRefresh), 12)
						]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBox).HeightOverride(200.f)
						[
							SNew(SBorder)
							.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
							.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.35f))
							.Padding(6.f)
							[
								SNew(SScrollBox)
								+ SScrollBox::Slot()[ SAssignNew(ServerList, SVerticalBox) ]
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 14)
					[
						SAssignNew(StatusText, STextBlock).Font(Font(11)).ColorAndOpacity(FLinearColor(1.f, 0.85f, 0.4f))
					]
					// Join by IP
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 18)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
						[
							SNew(SBox).WidthOverride(90.f)[ SNew(STextBlock).Text(FText::FromString(TEXT("IP"))).Font(Font(14)) ]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 10, 0)
						[
							SAssignNew(IpBox, SEditableTextBox).HintText(FText::FromString(TEXT("192.168.1.10"))).Font(Font(14))
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							MakeButton(FText::FromString(TEXT("Join IP")), FOnClicked::CreateSP(this, &SFPSMainMenu::OnJoinIp))
						]
					]
					// Host / Quit
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 8, 0)
						[
							MakeButton(FText::FromString(TEXT("Host game")), FOnClicked::CreateSP(this, &SFPSMainMenu::OnHost), 16)
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 8, 0)
						[
							SNew(SButton)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.ContentPadding(FMargin(18.f, 8.f))
							.IsEnabled_Lambda([this]() { return !bStartingLan; })
							.ToolTipText(FText::FromString(TEXT("Runs the server browser on this PC too, so players on the same network find this game under Refresh")))
							.OnClicked(FOnClicked::CreateSP(this, &SFPSMainMenu::OnHostLan))
							[
								SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(bStartingLan ? TEXT("Starting...") : TEXT("Host on LAN")); }).Font(Font(16, true))
							]
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							MakeButton(FText::FromString(TEXT("Quit")), FOnClicked::CreateSP(this, &SFPSMainMenu::OnQuit), 16)
						]
					]
				]
			]
		]
	];

	RebuildServerList();
	RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateSP(this, &SFPSMainMenu::Poll));
}

EActiveTimerReturnType SFPSMainMenu::Poll(double InCurrentTime, float InDeltaTime)
{
	RebuildServerList();
	return EActiveTimerReturnType::Continue;
}

void SFPSMainMenu::RebuildServerList()
{
	const UFPSBackendSubsystem* B = Backend();
	if (StatusText.IsValid())
	{
		const TArray<FString> Lines = B ? B->GetStatusLines() : TArray<FString>();
		// First line is the status/error message; numbered lines are the server list (shown below instead).
		FString Status;
		if (Lines.Num() > 0 && Lines[0].Len() > 0 && !FChar::IsDigit(Lines[0][0]))
		{
			Status = Lines[0];
		}
		StatusText->SetText(FText::FromString(Status));
	}

	const TArray<FBackendServerEntry> Servers = B ? B->GetServers() : TArray<FBackendServerEntry>();
	FString Key;
	for (const FBackendServerEntry& S : Servers)
	{
		Key += FString::Printf(TEXT("%s|%s|%d|%d|%d;"), *S.Name, *S.Endpoint(), S.Players, S.MaxPlayers, S.bLan ? 1 : 0);
	}
	if (Key == ServersKey && ServerList->NumSlots() > 0)
	{
		return;
	}
	ServersKey = Key;
	ServerList->ClearChildren();
	if (Servers.Num() == 0)
	{
		ServerList->AddSlot().AutoHeight().Padding(4.f)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("No servers yet - press Refresh, or host your own."))).Font(Font(12)).ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f))
		];
		return;
	}
	for (int32 i = 0; i < Servers.Num(); ++i)
	{
		const FBackendServerEntry& S = Servers[i];
		const bool bFull = S.MaxPlayers > 0 && S.Players >= S.MaxPlayers;
		ServerList->AddSlot().AutoHeight().Padding(2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(FText::FromString(S.Name)).Font(Font(13, true)) ]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("%s%s   %d/%d players   %s"), S.bLan ? TEXT("[LAN]   ") : TEXT(""), *S.Map, S.Players, S.MaxPlayers, *S.Endpoint())))
					.Font(Font(11)).ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.IsEnabled(!bFull)
				.ContentPadding(FMargin(16.f, 6.f))
				.OnClicked(FOnClicked::CreateSP(this, &SFPSMainMenu::OnJoinServer, i))
				[
					SNew(STextBlock).Text(FText::FromString(bFull ? TEXT("Full") : TEXT("Join"))).Font(Font(13, true))
				]
			]
		];
	}
}

FReply SFPSMainMenu::OnRefresh()
{
	if (UFPSBackendSubsystem* B = Backend())
	{
		B->RefreshServers();
	}
	return FReply::Handled();
}

FReply SFPSMainMenu::OnHost()
{
	if (UFPSBackendSubsystem* B = Backend())
	{
		B->UseConfiguredBackendForHosting();
	}
	StartListenServer();
	return FReply::Handled();
}

FReply SFPSMainMenu::OnHostLan()
{
	UFPSBackendSubsystem* B = Backend();
	if (!B || bStartingLan)
	{
		return FReply::Handled();
	}
	bStartingLan = true;
	if (StatusText.IsValid())
	{
		StatusText->SetText(FText::FromString(TEXT("Starting the LAN server on this PC...")));
	}
	TWeakPtr<SFPSMainMenu> WeakThis = SharedThis(this);
	B->PrepareLanHost([WeakThis](bool bOk, const FString& Error)
	{
		const TSharedPtr<SFPSMainMenu> Menu = WeakThis.Pin();
		if (!Menu.IsValid())
		{
			return;
		}
		Menu->bStartingLan = false;
		if (!bOk)
		{
			UE_LOG(LogTemp, Warning, TEXT("[MENU] LAN host failed: %s"), *Error);
			if (Menu->StatusText.IsValid())
			{
				Menu->StatusText->SetText(FText::FromString(Error));
			}
			return;
		}
		Menu->StartListenServer();
	});
	return FReply::Handled();
}

void SFPSMainMenu::StartListenServer()
{
	APlayerController* P = PC.Get();
	if (!P)
	{
		return;
	}
	const FString Options = TEXT("listen") + TravelOptions() + BotOptions();
	const TArray<FFPSMapEntry>& MapEntries = GetDefault<UFPSMapList>()->Maps;
	const FString MapPath = MapEntries.IsValidIndex(SelectedMap) ? MapEntries[SelectedMap].Path : FString(TEXT("/Game/Maps/TestMap"));
	UE_LOG(LogTemp, Warning, TEXT("[MENU] host %s ?%s"), *MapPath, *Options);
	Close();
	UGameplayStatics::OpenLevel(P, FName(*MapPath), true, Options);
}

FReply SFPSMainMenu::OnJoinIp()
{
	APlayerController* P = PC.Get();
	const FString Address = IpBox.IsValid() ? IpBox->GetText().ToString().TrimStartAndEnd() : FString();
	if (!P || Address.IsEmpty())
	{
		if (StatusText.IsValid())
		{
			StatusText->SetText(FText::FromString(TEXT("Type the host's IP address first")));
		}
		return FReply::Handled();
	}
	const FString URL = Address + TravelOptions();
	UE_LOG(LogTemp, Warning, TEXT("[MENU] join %s"), *URL);
	Close();
	P->ClientTravel(URL, TRAVEL_Absolute);
	return FReply::Handled();
}

FReply SFPSMainMenu::OnJoinServer(int32 Index)
{
	APlayerController* P = PC.Get();
	const UFPSBackendSubsystem* B = Backend();
	if (!P || !B || !B->GetServers().IsValidIndex(Index))
	{
		return FReply::Handled();
	}
	const FString URL = B->GetServers()[Index].Endpoint() + TravelOptions();
	UE_LOG(LogTemp, Warning, TEXT("[MENU] join server %s"), *URL);
	Close();
	P->ClientTravel(URL, TRAVEL_Absolute);
	return FReply::Handled();
}

FReply SFPSMainMenu::OnQuit()
{
	if (APlayerController* P = PC.Get())
	{
		UKismetSystemLibrary::QuitGame(P, P, EQuitPreference::Quit, false);
	}
	return FReply::Handled();
}
