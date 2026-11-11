#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Interfaces/IHttpRequest.h"
#include "FPSBackendSubsystem.generated.h"

USTRUCT()
struct FBackendServerEntry
{
	GENERATED_BODY()

	FString Name;
	FString Address;
	int32 Port = 0;
	FString Map;
	int32 Players = 0;
	int32 MaxPlayers = 0;

	FString Endpoint() const { return FString::Printf(TEXT("%s:%d"), *Address, Port); }
};

/**
 * Talks to the FPSBackend service (server browser + matchmaking).
 * Game servers register and send heartbeats; players list servers or queue for a match.
 * Backend URL: -Backend=http://host:8080 on the command line, default http://127.0.0.1:8080.
 */
UCLASS()
class FPSGAME_API UFPSBackendSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// --- Game server side
	void StartHosting(UWorld* World);
	void StopHosting();

	// --- Player side
	void RefreshServers();
	void JoinServer(int32 Index);
	void FindMatch(const FString& PlayerName);
	void CancelMatch();

	const TArray<FBackendServerEntry>& GetServers() const { return Servers; }
	// Lines for the HUD (server list, queue status, errors).
	TArray<FString> GetStatusLines() const;

private:
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> MakeRequest(const FString& Verb, const FString& Path, const FString& Body = FString());
	void SendHeartbeat();
	void PollTicket();
	void Travel(const FString& Endpoint);
	void SetStatus(const FString& Message);

	FString BackendUrl;
	FString StatusMessage;
	double StatusTime = 0.0;
	TArray<FBackendServerEntry> Servers;
	double ServersTime = -1000.0;

	TWeakObjectPtr<UWorld> HostWorld;
	FString ServerId;
	FString ServerToken;
	FTimerHandle TimerHandle_Heartbeat;

	FString Ticket;
	FString TicketStatus;
	FTimerHandle TimerHandle_Poll;
};
