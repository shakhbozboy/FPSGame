#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Interfaces/IHttpRequest.h"
#include "Containers/Ticker.h"
#include "FPSBackendSubsystem.generated.h"

USTRUCT()
struct FBackendServerEntry
{
	GENERATED_BODY()

	FString Id;
	FString Name;
	FString Address;
	int32 Port = 0;
	FString Map;
	int32 Players = 0;
	int32 MaxPlayers = 0;
	// Found by LAN discovery (a backend running on a PC on this network) rather than the configured backend.
	bool bLan = false;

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

	// --- LAN: run the backend on this PC so players on the same network can find the game.
	// Starts Backend/fps-backend.exe if no backend answers on this PC yet, waits until it is up, then
	// points hosting at it. OnReady(true) = host now; OnReady(false, error) = could not start it.
	void PrepareLanHost(TFunction<void(bool bOk, const FString& Error)> OnReady);
	// Plain "Host game": register with the configured backend again.
	void UseConfiguredBackendForHosting() { bLanHost = false; }

	// --- Player side
	// Fetches the configured backend's list and also looks for backends on the LAN.
	void RefreshServers();
	void JoinServer(int32 Index);
	void FindMatch(const FString& PlayerName);
	void CancelMatch();

	const TArray<FBackendServerEntry>& GetServers() const { return Servers; }
	// Lines for the HUD (server list, queue status, errors).
	TArray<FString> GetStatusLines() const;

private:
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> MakeRequest(const FString& Verb, const FString& Path, const FString& Body = FString());
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> MakeRequestTo(const FString& BaseUrl, const FString& Verb, const FString& Path, const FString& Body = FString());
	// Where this game registers when hosting: the LAN backend on this PC, or the configured one.
	const FString& HostingUrl() const { return bLanHost ? LocalBackendUrl : BackendUrl; }
	void SendHeartbeat();
	void PollTicket();
	void Travel(const FString& Endpoint);
	void SetStatus(const FString& Message);

	// LAN backend process (only if this game started it; stopped when the game closes).
	FString FindLanBackendExe() const;
	void WaitForLocalBackend(int32 AttemptsLeft, TFunction<void(bool, const FString&)> OnReady);
	void StopLanBackend();
	FProcHandle LanBackendProcess;
	bool bLanHost = false;

	// LAN discovery: broadcast a probe, collect answers for a moment, then ask each backend for its servers.
	void DiscoverLan();
	bool TickDiscovery(float DeltaTime);
	void FetchLanServers(const FString& Ip, int32 Port);
	void RebuildServerList();
	class FSocket* DiscoverySocket = nullptr;
	FTSTicker::FDelegateHandle DiscoveryTicker;
	double DiscoveryEndTime = 0.0;
	TSet<FString> DiscoveredBackends;
	// Random per probe; only replies that echo it are accepted.
	FString DiscoveryNonce;
	TArray<FBackendServerEntry> RemoteServers;
	TArray<FBackendServerEntry> LanServers;

	FString BackendUrl;
	// Backend on this PC used for LAN hosting, and the UDP port backends answer discovery on.
	FString LocalBackendUrl = TEXT("http://127.0.0.1:8080");
	int32 DiscoveryPort = 8081;
	float DiscoverySeconds = 1.5f;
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
