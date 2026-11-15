#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class APlayerController;
class SEditableTextBox;
class SVerticalBox;
class STextBlock;
class UFPSBackendSubsystem;

// Start menu: pick a name and team, then host (online or LAN), join a server from the list, or join by IP.
// The choices travel to the server as URL options (?Team=0|1&Name=...).
class SFPSMainMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFPSMainMenu) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, OwnerPC)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Puts the menu on screen for this local player (mouse cursor on, game input off).
	static void Show(APlayerController* PC);

private:
	TWeakObjectPtr<APlayerController> PC;
	int32 Team = -1; // -1 auto, 0 A, 1 B
	TSharedPtr<SEditableTextBox> NameBox;
	TSharedPtr<SEditableTextBox> IpBox;
	TSharedPtr<SVerticalBox> ServerList;
	TSharedPtr<STextBlock> StatusText;
	FString ServersKey;

	UFPSBackendSubsystem* Backend() const;
	FString TravelOptions() const;
	void Close();

	FReply OnRefresh();
	FReply OnHost();
	FReply OnHostLan();
	// Opens the game map as a listen server (the host plays too).
	void StartListenServer();
	bool bStartingLan = false;
	FReply OnJoinIp();
	FReply OnJoinServer(int32 Index);
	FReply OnQuit();

	EActiveTimerReturnType Poll(double InCurrentTime, float InDeltaTime);
	void RebuildServerList();
};
