#include "FPSBackendSubsystem.h"
#include "FPSGameMode.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "IPAddress.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"

namespace
{
	/** LAN IP of the adapter this machine uses to reach the backend (no packets are sent). */
	FString FindLocalAddressToward(const FString& BackendUrl)
	{
		ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (!SS)
		{
			return FString();
		}
		FString Host = BackendUrl;
		Host.RemoveFromStart(TEXT("http://"));
		Host.RemoveFromStart(TEXT("https://"));
		Host.Split(TEXT("/"), &Host, nullptr);
		Host.Split(TEXT(":"), &Host, nullptr);

		TSharedPtr<FInternetAddr> Remote = SS->GetAddressFromString(Host);
		if (!Remote.IsValid())
		{
			const FAddressInfoResult Info = SS->GetAddressInfo(*Host, nullptr, EAddressInfoFlags::Default, NAME_None);
			if (Info.Results.Num() > 0)
			{
				Remote = Info.Results[0].Address;
			}
		}
		FString Result;
		if (Remote.IsValid())
		{
			Remote->SetPort(9);
			if (FSocket* Socket = SS->CreateSocket(NAME_DGram, TEXT("LocalAddrProbe"), Remote->GetProtocolType()))
			{
				if (Socket->Connect(*Remote))
				{
					const TSharedRef<FInternetAddr> Local = SS->CreateInternetAddr();
					Socket->GetAddress(*Local);
					Result = Local->ToString(false);
				}
				SS->DestroySocket(Socket);
			}
		}
		if (Result.IsEmpty() || Result == TEXT("0.0.0.0"))
		{
			bool bCanBindAll = false;
			const TSharedRef<FInternetAddr> Local = SS->GetLocalHostAddr(*GLog, bCanBindAll);
			Result = Local->ToString(false);
		}
		return Result;
	}
}

namespace
{
	bool ParseIpv4(const FString& Ip, int32 (&Octets)[4])
	{
		TArray<FString> Parts;
		if (Ip.ParseIntoArray(Parts, TEXT("."), false) != 4)
		{
			return false;
		}
		for (int32 i = 0; i < 4; ++i)
		{
			if (Parts[i].IsEmpty() || Parts[i].Len() > 3 || !Parts[i].IsNumeric())
			{
				return false;
			}
			Octets[i] = FCString::Atoi(*Parts[i]);
			if (Octets[i] > 255)
			{
				return false;
			}
		}
		return true;
	}

	// 10/8, 172.16/12, 192.168/16, 127/8: addresses a LAN game may come from or point to.
	bool IsPrivateOrLoopbackIpv4(const FString& Ip)
	{
		int32 O[4];
		return ParseIpv4(Ip, O) && (O[0] == 10 || O[0] == 127 || (O[0] == 172 && O[1] >= 16 && O[1] <= 31) || (O[0] == 192 && O[1] == 168));
	}

	// Something players are sent to with ClientTravel: an IPv4 literal or a plain host name.
	// No '?', '/', '#', ':' or spaces, so a server list entry can't add travel options or a path.
	bool IsValidServerAddress(const FString& Address)
	{
		int32 O[4];
		if (ParseIpv4(Address, O))
		{
			return true;
		}
		if (Address.IsEmpty() || Address.Len() > 253 || Address.StartsWith(TEXT("-")) || Address.Contains(TEXT("..")))
		{
			return false;
		}
		for (const TCHAR C : Address)
		{
			if (!FChar::IsAlnum(C) && C != TEXT('-') && C != TEXT('.'))
			{
				return false;
			}
		}
		return true;
	}

	// "/servers" JSON -> entries. LanIp: the LAN backend's address; a host on that PC registered as loopback,
	// so players elsewhere on the network reach it at the address that answered discovery.
	bool ParseServerList(const FHttpResponsePtr& Response, TArray<FBackendServerEntry>& Out, const FString& LanIp = FString())
	{
		TArray<TSharedPtr<FJsonValue>> List;
		if (!Response.IsValid() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), List))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : List)
		{
			const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Obj.IsValid())
			{
				continue;
			}
			FBackendServerEntry Entry;
			Obj->TryGetStringField(TEXT("id"), Entry.Id);
			Entry.Name = Obj->GetStringField(TEXT("name"));
			Entry.Address = Obj->GetStringField(TEXT("address"));
			Entry.Port = Obj->GetIntegerField(TEXT("port"));
			Entry.Map = Obj->GetStringField(TEXT("map"));
			Entry.Players = Obj->GetIntegerField(TEXT("players"));
			Entry.MaxPlayers = Obj->GetIntegerField(TEXT("max_players"));
			if (!LanIp.IsEmpty())
			{
				Entry.bLan = true;
				if (Entry.Address.StartsWith(TEXT("127.")) || Entry.Address == TEXT("0.0.0.0") || Entry.Address == TEXT("::1"))
				{
					Entry.Address = LanIp;
				}
				// A LAN backend may only point players at private addresses (its own PC or others on the LAN).
				if (!IsPrivateOrLoopbackIpv4(Entry.Address))
				{
					UE_LOG(LogTemp, Warning, TEXT("[BACKEND] ignoring LAN entry '%s' with non-private address %s"), *Entry.Name, *Entry.Address);
					continue;
				}
			}
			if (!IsValidServerAddress(Entry.Address) || Entry.Port < 1 || Entry.Port > 65535)
			{
				UE_LOG(LogTemp, Warning, TEXT("[BACKEND] ignoring server '%s' with invalid endpoint %s:%d"), *Entry.Name, *Entry.Address, Entry.Port);
				continue;
			}
			Out.Add(MoveTemp(Entry));
		}
		return true;
	}

	TSharedPtr<FJsonObject> ParseObject(const FHttpResponsePtr& Response)
	{
		TSharedPtr<FJsonObject> Object;
		if (Response.IsValid())
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Object);
		}
		return Object;
	}

	FString ToJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Out));
		return Out;
	}
}

void UFPSBackendSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Command line (-Backend=...) wins, then Config/DefaultGame.ini [FPSBackend] Url=..., then localhost.
	BackendUrl = TEXT("http://127.0.0.1:8080");
	GConfig->GetString(TEXT("FPSBackend"), TEXT("Url"), BackendUrl, GGameIni);
	FParse::Value(FCommandLine::Get(), TEXT("Backend="), BackendUrl);
	BackendUrl.RemoveFromEnd(TEXT("/"));
	GConfig->GetString(TEXT("FPSBackend"), TEXT("LanBackendUrl"), LocalBackendUrl, GGameIni);
	GConfig->GetInt(TEXT("FPSBackend"), TEXT("DiscoveryPort"), DiscoveryPort, GGameIni);
	GConfig->GetFloat(TEXT("FPSBackend"), TEXT("DiscoverySeconds"), DiscoverySeconds, GGameIni);
}

void UFPSBackendSubsystem::Deinitialize()
{
	StopHosting();
	CancelMatch();
	FTSTicker::GetCoreTicker().RemoveTicker(DiscoveryTicker);
	if (DiscoverySocket)
	{
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(DiscoverySocket);
		DiscoverySocket = nullptr;
	}
	StopLanBackend();
	Super::Deinitialize();
}

TSharedRef<IHttpRequest, ESPMode::ThreadSafe> UFPSBackendSubsystem::MakeRequest(const FString& Verb, const FString& Path, const FString& Body)
{
	return MakeRequestTo(BackendUrl, Verb, Path, Body);
}

TSharedRef<IHttpRequest, ESPMode::ThreadSafe> UFPSBackendSubsystem::MakeRequestTo(const FString& BaseUrl, const FString& Verb, const FString& Path, const FString& Body)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(BaseUrl + Path);
	Request->SetVerb(Verb);
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetTimeout(5.f);
	if (!Body.IsEmpty())
	{
		Request->SetContentAsString(Body);
	}
	return Request;
}

void UFPSBackendSubsystem::SetStatus(const FString& Message)
{
	StatusMessage = Message;
	StatusTime = FPlatformTime::Seconds();
	UE_LOG(LogTemp, Warning, TEXT("[BACKEND] %s"), *Message);
}

// ---------------------------------------------------------------- game server

void UFPSBackendSubsystem::StartHosting(UWorld* World)
{
	if (!World || !ServerId.IsEmpty())
	{
		return;
	}
	HostWorld = World;

	FString Name;
	if (!FParse::Value(FCommandLine::Get(), TEXT("ServerName="), Name))
	{
		Name = FString::Printf(TEXT("%s's game"), FPlatformProcess::ComputerName());
	}
	FString PublicAddress;
	FParse::Value(FCommandLine::Get(), TEXT("PublicAddress="), PublicAddress);

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("name"), Name);
	Body->SetNumberField(TEXT("port"), World->URL.Port);
	Body->SetStringField(TEXT("map"), UGameplayStatics::GetCurrentLevelName(World));
	Body->SetNumberField(TEXT("max_players"), 10);
	if (!PublicAddress.IsEmpty())
	{
		Body->SetStringField(TEXT("address"), PublicAddress);
	}
	const FString LocalAddress = FindLocalAddressToward(HostingUrl());
	if (!LocalAddress.IsEmpty())
	{
		Body->SetStringField(TEXT("local_address"), LocalAddress);
	}
	UE_LOG(LogTemp, Warning, TEXT("[BACKEND] registering, local address %s"), *LocalAddress);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequestTo(HostingUrl(), TEXT("POST"), TEXT("/servers/register"), ToJson(Body));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, Name](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		const TSharedPtr<FJsonObject> Json = ParseObject(Response);
		if (!bOk || !Json.IsValid() || !Json->TryGetStringField(TEXT("id"), ServerId))
		{
			SetStatus(FString::Printf(TEXT("Could not register with backend %s (is it running?)"), *HostingUrl()));
			return;
		}
		Json->TryGetStringField(TEXT("token"), ServerToken);
		SetStatus(FString::Printf(TEXT("Registered \"%s\" with backend"), *Name));
		if (UWorld* World = HostWorld.Get())
		{
			World->GetTimerManager().SetTimer(TimerHandle_Heartbeat, FTimerDelegate::CreateUObject(this, &UFPSBackendSubsystem::SendHeartbeat), 5.f, true, 0.5f);
		}
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::SendHeartbeat()
{
	UWorld* World = HostWorld.Get();
	if (!World || ServerId.IsEmpty())
	{
		return;
	}
	const AGameStateBase* GameState = World->GetGameState();
	int32 Players = 0;
	if (GameState)
	{
		for (const APlayerState* PS : GameState->PlayerArray)
		{
			// The headless host's own spectator is not a player.
			if (PS && !PS->IsOnlyASpectator())
			{
				++Players;
			}
		}
	}
	if (World->GetNetMode() == NM_ListenServer && !AFPSGameMode::IsHeadlessHost(World))
	{
		// The host's own player counts too; on a dedicated server there is no local player.
		Players = FMath::Max(Players, 1);
	}

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("token"), ServerToken);
	Body->SetNumberField(TEXT("players"), Players);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequestTo(HostingUrl(), TEXT("POST"), FString::Printf(TEXT("/servers/%s/heartbeat"), *ServerId), ToJson(Body));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		if (bOk && Response.IsValid() && Response->GetResponseCode() == 404)
		{
			// Backend restarted or dropped us: register again.
			ServerId.Empty();
			if (UWorld* World = HostWorld.Get())
			{
				World->GetTimerManager().ClearTimer(TimerHandle_Heartbeat);
				StartHosting(World);
			}
		}
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::StopHosting()
{
	if (UWorld* World = HostWorld.Get())
	{
		World->GetTimerManager().ClearTimer(TimerHandle_Heartbeat);
	}
	if (!ServerId.IsEmpty())
	{
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("token"), ServerToken);
		MakeRequestTo(HostingUrl(), TEXT("POST"), FString::Printf(TEXT("/servers/%s/unregister"), *ServerId), ToJson(Body))->ProcessRequest();
		ServerId.Empty();
	}
}

// ---------------------------------------------------------------- player

void UFPSBackendSubsystem::RefreshServers()
{
	SetStatus(TEXT("Fetching server list..."));
	DiscoverLan();
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequest(TEXT("GET"), TEXT("/servers"));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		TArray<FBackendServerEntry> Fetched;
		if (!bOk || !ParseServerList(Response, Fetched))
		{
			RemoteServers.Reset();
			RebuildServerList();
			SetStatus(LanServers.Num() > 0 ? FString::Printf(TEXT("Backend %s not reachable - showing LAN games"), *BackendUrl)
				: FString::Printf(TEXT("Backend %s not reachable - looking for LAN games..."), *BackendUrl));
			return;
		}
		RemoteServers = MoveTemp(Fetched);
		RebuildServerList();
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::RebuildServerList()
{
	Servers = RemoteServers;
	for (const FBackendServerEntry& Lan : LanServers)
	{
		if (!Servers.ContainsByPredicate([&](const FBackendServerEntry& S) { return S.Endpoint() == Lan.Endpoint(); }))
		{
			Servers.Add(Lan);
		}
	}
	ServersTime = FPlatformTime::Seconds();
	SetStatus(Servers.Num() > 0 ? FString::Printf(TEXT("%d server(s) - type JoinServer <number>"), Servers.Num()) : TEXT("No servers running"));
}

void UFPSBackendSubsystem::JoinServer(int32 Index)
{
	if (!Servers.IsValidIndex(Index - 1))
	{
		SetStatus(TEXT("No such server - type Servers first"));
		return;
	}
	Travel(Servers[Index - 1].Endpoint());
}

void UFPSBackendSubsystem::FindMatch(const FString& PlayerName)
{
	if (!Ticket.IsEmpty())
	{
		SetStatus(TEXT("Already searching - type CancelMatch to stop"));
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("player_name"), PlayerName);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequest(TEXT("POST"), TEXT("/matchmaking/queue"), ToJson(Body));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		const TSharedPtr<FJsonObject> Json = ParseObject(Response);
		if (!bOk || !Json.IsValid() || !Json->TryGetStringField(TEXT("ticket"), Ticket))
		{
			SetStatus(FString::Printf(TEXT("Backend %s not reachable"), *BackendUrl));
			return;
		}
		TicketStatus = TEXT("Searching for a match...");
		if (UGameInstance* GI = GetGameInstance())
		{
			GI->GetTimerManager().SetTimer(TimerHandle_Poll, FTimerDelegate::CreateUObject(this, &UFPSBackendSubsystem::PollTicket), 1.f, true);
		}
		SetStatus(TicketStatus);
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::PollTicket()
{
	if (Ticket.IsEmpty())
	{
		return;
	}
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequest(TEXT("GET"), FString::Printf(TEXT("/matchmaking/%s"), *Ticket));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		const TSharedPtr<FJsonObject> Json = ParseObject(Response);
		if (!bOk || !Json.IsValid())
		{
			TicketStatus = TEXT("Searching... (backend not answering)");
			return;
		}
		const FString Status = Json->GetStringField(TEXT("status"));
		if (Status == TEXT("matched"))
		{
			const FString Address = Json->GetStringField(TEXT("address"));
			SetStatus(FString::Printf(TEXT("Match found on %s - joining"), *Json->GetStringField(TEXT("server_name"))));
			Ticket.Empty();
			TicketStatus.Empty();
			if (UGameInstance* GI = GetGameInstance())
			{
				GI->GetTimerManager().ClearTimer(TimerHandle_Poll);
			}
			Travel(Address);
		}
		else
		{
			TicketStatus = FString::Printf(TEXT("Searching for a match... %ds (position %d)"),
				(int32)Json->GetNumberField(TEXT("waited_secs")), (int32)Json->GetNumberField(TEXT("position")));
		}
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::CancelMatch()
{
	if (UGameInstance* GI = GetGameInstance())
	{
		GI->GetTimerManager().ClearTimer(TimerHandle_Poll);
	}
	if (!Ticket.IsEmpty())
	{
		MakeRequest(TEXT("DELETE"), FString::Printf(TEXT("/matchmaking/%s"), *Ticket))->ProcessRequest();
		Ticket.Empty();
		TicketStatus.Empty();
		SetStatus(TEXT("Matchmaking cancelled"));
	}
}

void UFPSBackendSubsystem::Travel(const FString& Endpoint)
{
	UGameInstance* GI = GetGameInstance();
	APlayerController* PC = GI ? GI->GetFirstLocalPlayerController() : nullptr;
	if (!PC)
	{
		SetStatus(TEXT("No local player to travel"));
		return;
	}
	UE_LOG(LogTemp, Warning, TEXT("[BACKEND] travelling to %s"), *Endpoint);
	PC->ClientTravel(Endpoint, TRAVEL_Absolute);
}

TArray<FString> UFPSBackendSubsystem::GetStatusLines() const
{
	TArray<FString> Lines;
	const double Now = FPlatformTime::Seconds();
	if (!TicketStatus.IsEmpty())
	{
		Lines.Add(TicketStatus);
	}
	else if (!StatusMessage.IsEmpty() && Now - StatusTime < 8.0)
	{
		Lines.Add(StatusMessage);
	}
	if (Now - ServersTime < 20.0)
	{
		for (int32 i = 0; i < Servers.Num(); ++i)
		{
			const FBackendServerEntry& S = Servers[i];
			Lines.Add(FString::Printf(TEXT("%d. %s   %d/%d   %s   %s"), i + 1, *S.Name, S.Players, S.MaxPlayers, *S.Map, *S.Endpoint()));
		}
	}
	return Lines;
}

// ---------------------------------------------------------------- LAN hosting

FString UFPSBackendSubsystem::FindLanBackendExe() const
{
	TArray<FString> Candidates;
	FString Configured;
	// Only fixed places inside the project or the game's install folder: never the working directory,
	// so a planted fps-backend.exe next to a shortcut or in Downloads is never run.
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	const FString InstallDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
	if (GConfig->GetString(TEXT("FPSBackend"), TEXT("LanBackendExe"), Configured, GGameIni) && !Configured.IsEmpty() && FPaths::IsRelative(Configured))
	{
		Candidates.Add(FPaths::Combine(ProjectDir, Configured)); // relative to the project only
	}
	Candidates.Add(FPaths::Combine(ProjectDir, TEXT("Backend/target/release/fps-backend.exe")));
	Candidates.Add(FPaths::Combine(ProjectDir, TEXT("Backend/fps-backend.exe")));
	Candidates.Add(FPaths::Combine(InstallDir, TEXT("fps-backend.exe")));
	for (const FString& Candidate : Candidates)
	{
		FString Full = FPaths::ConvertRelativePathToFull(Candidate);
		FPaths::NormalizeFilename(Full);
		FPaths::CollapseRelativeDirectories(Full);
		const bool bInside = FPaths::IsUnderDirectory(Full, ProjectDir) || FPaths::IsUnderDirectory(Full, InstallDir);
		if (bInside && FPaths::FileExists(Full))
		{
			return Full;
		}
	}
	return FString();
}

void UFPSBackendSubsystem::PrepareLanHost(TFunction<void(bool bOk, const FString& Error)> OnReady)
{
	// A backend may already be running on this PC (an earlier session, or StartBackend.bat): use it.
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequestTo(LocalBackendUrl, TEXT("GET"), TEXT("/health"));
	Request->SetTimeout(1.f);
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, OnReady](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		if (bOk && Response.IsValid() && Response->GetResponseCode() == 200)
		{
			bLanHost = true;
			SetStatus(TEXT("LAN server ready"));
			OnReady(true, FString());
			return;
		}
		const FString Exe = FindLanBackendExe();
		if (Exe.IsEmpty())
		{
			SetStatus(TEXT("fps-backend.exe not found (build it with Backend/StartBackend.bat)"));
			OnReady(false, TEXT("fps-backend.exe not found (build it with Backend/StartBackend.bat)"));
			return;
		}
		SetStatus(TEXT("Starting LAN server..."));
		UE_LOG(LogTemp, Warning, TEXT("[BACKEND] starting LAN backend %s"), *Exe);
		LanBackendProcess = FPlatformProcess::CreateProc(*Exe, TEXT(""), true, true, true, nullptr, 0, *FPaths::GetPath(Exe), nullptr);
		if (!LanBackendProcess.IsValid())
		{
			SetStatus(TEXT("Could not start fps-backend.exe"));
			OnReady(false, TEXT("Could not start fps-backend.exe"));
			return;
		}
		WaitForLocalBackend(30, OnReady);
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::WaitForLocalBackend(int32 AttemptsLeft, TFunction<void(bool, const FString&)> OnReady)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequestTo(LocalBackendUrl, TEXT("GET"), TEXT("/health"));
	Request->SetTimeout(1.f);
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, AttemptsLeft, OnReady](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		if (bOk && Response.IsValid() && Response->GetResponseCode() == 200)
		{
			bLanHost = true;
			SetStatus(TEXT("LAN server ready"));
			OnReady(true, FString());
			return;
		}
		if (AttemptsLeft <= 0 || !FPlatformProcess::IsProcRunning(LanBackendProcess))
		{
			StopLanBackend();
			SetStatus(TEXT("LAN server did not start (is port 8080 in use?)"));
			OnReady(false, TEXT("LAN server did not start (is port 8080 in use?)"));
			return;
		}
		UGameInstance* GI = GetGameInstance();
		if (!GI)
		{
			return;
		}
		FTimerHandle Retry;
		GI->GetTimerManager().SetTimer(Retry, FTimerDelegate::CreateWeakLambda(this, [this, AttemptsLeft, OnReady]()
		{
			WaitForLocalBackend(AttemptsLeft - 1, OnReady);
		}), 0.2f, false);
	});
	Request->ProcessRequest();
}

void UFPSBackendSubsystem::StopLanBackend()
{
	if (LanBackendProcess.IsValid())
	{
		if (FPlatformProcess::IsProcRunning(LanBackendProcess))
		{
			FPlatformProcess::TerminateProc(LanBackendProcess, true);
		}
		FPlatformProcess::CloseProc(LanBackendProcess);
	}
	bLanHost = false;
}

// ---------------------------------------------------------------- LAN discovery

void UFPSBackendSubsystem::DiscoverLan()
{
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SS)
	{
		return;
	}
	if (!DiscoverySocket)
	{
		DiscoverySocket = SS->CreateSocket(NAME_DGram, TEXT("FPSLanDiscovery"), FNetworkProtocolTypes::IPv4);
		if (!DiscoverySocket)
		{
			return;
		}
		DiscoverySocket->SetBroadcast(true);
		DiscoverySocket->SetNonBlocking(true);
		const TSharedRef<FInternetAddr> Any = SS->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Any->SetAnyAddress();
		Any->SetPort(0);
		DiscoverySocket->Bind(*Any);
	}
	LanServers.Reset();
	DiscoveredBackends.Reset();

	// Windows sends 255.255.255.255 out of one adapter only, so also hit each adapter's own subnet (assumed /24).
	TSet<FString> Targets = { TEXT("255.255.255.255") };
	TArray<TSharedPtr<FInternetAddr>> Adapters;
	if (SS->GetLocalAdapterAddresses(Adapters))
	{
		for (const TSharedPtr<FInternetAddr>& Adapter : Adapters)
		{
			FString Ip = Adapter.IsValid() ? Adapter->ToString(false) : FString();
			TArray<FString> Parts;
			if (Ip.ParseIntoArray(Parts, TEXT(".")) == 4 && Parts[0] != TEXT("127") && !(Parts[0] == TEXT("169") && Parts[1] == TEXT("254")))
			{
				Targets.Add(FString::Printf(TEXT("%s.%s.%s.255"), *Parts[0], *Parts[1], *Parts[2]));
			}
		}
	}
	DiscoveryNonce = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower(); // 32 hex digits
	const FTCHARToUTF8 Probe(*(FString(TEXT("FPS_DISCOVER_V1 ")) + DiscoveryNonce));
	for (const FString& Target : Targets)
	{
		bool bValid = false;
		const TSharedRef<FInternetAddr> To = SS->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		To->SetIp(*Target, bValid);
		To->SetPort(DiscoveryPort);
		int32 Sent = 0;
		if (bValid)
		{
			DiscoverySocket->SendTo(reinterpret_cast<const uint8*>(Probe.Get()), Probe.Length(), Sent, *To);
		}
	}
	DiscoveryEndTime = FPlatformTime::Seconds() + DiscoverySeconds;
	if (!DiscoveryTicker.IsValid())
	{
		DiscoveryTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UFPSBackendSubsystem::TickDiscovery), 0.05f);
	}
}

bool UFPSBackendSubsystem::TickDiscovery(float DeltaTime)
{
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	uint32 Pending = 0;
	while (SS && DiscoverySocket && DiscoverySocket->HasPendingData(Pending))
	{
		uint8 Buffer[128];
		int32 Read = 0;
		const TSharedRef<FInternetAddr> From = SS->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		if (!DiscoverySocket->RecvFrom(Buffer, sizeof(Buffer), Read, *From) || Read <= 0)
		{
			break;
		}
		// Expected: "FPS_BACKEND_V1 <port> <our nonce>" from a private address. Anything else is ignored.
		const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Buffer), Read);
		const FString Reply(Converted.Length(), Converted.Get());
		TArray<FString> Parts;
		Reply.ParseIntoArrayWS(Parts);
		const FString Ip = From->ToString(false);
		const int32 PortNum = Parts.Num() == 3 && Parts[1].IsNumeric() && Parts[1].Len() <= 5 ? FCString::Atoi(*Parts[1]) : 0;
		if (Parts.Num() != 3 || Parts[0] != TEXT("FPS_BACKEND_V1") || Parts[2] != DiscoveryNonce || PortNum < 1 || PortNum > 65535
			|| !IsPrivateOrLoopbackIpv4(Ip))
		{
			UE_LOG(LogTemp, Verbose, TEXT("[BACKEND] ignored discovery reply from %s"), *Ip);
			continue;
		}
		const FString Key = FString::Printf(TEXT("%s:%d"), *Ip, PortNum);
		if (!DiscoveredBackends.Contains(Key))
		{
			DiscoveredBackends.Add(Key);
			UE_LOG(LogTemp, Warning, TEXT("[BACKEND] found LAN backend %s"), *Key);
			FetchLanServers(Ip, PortNum);
		}
	}
	if (FPlatformTime::Seconds() >= DiscoveryEndTime)
	{
		DiscoveryTicker.Reset();
		return false; // stop ticking until the next refresh
	}
	return true;
}

void UFPSBackendSubsystem::FetchLanServers(const FString& Ip, int32 Port)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequestTo(FString::Printf(TEXT("http://%s:%d"), *Ip, Port), TEXT("GET"), TEXT("/servers"));
	Request->SetTimeout(2.f);
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, Ip](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		TArray<FBackendServerEntry> Found;
		if (bOk && ParseServerList(Response, Found, Ip))
		{
			for (FBackendServerEntry& Entry : Found)
			{
				// The same backend answers once per network adapter of its PC: keep each server once.
				if (!LanServers.ContainsByPredicate([&](const FBackendServerEntry& S)
					{ return S.Endpoint() == Entry.Endpoint() || (!S.Id.IsEmpty() && S.Id == Entry.Id); }))
				{
					UE_LOG(LogTemp, Warning, TEXT("[BACKEND] LAN server \"%s\" at %s (%d/%d)"), *Entry.Name, *Entry.Endpoint(), Entry.Players, Entry.MaxPlayers);
					LanServers.Add(MoveTemp(Entry));
				}
			}
			RebuildServerList();
		}
	});
	Request->ProcessRequest();
}
