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
}

void UFPSBackendSubsystem::Deinitialize()
{
	StopHosting();
	CancelMatch();
	Super::Deinitialize();
}

TSharedRef<IHttpRequest, ESPMode::ThreadSafe> UFPSBackendSubsystem::MakeRequest(const FString& Verb, const FString& Path, const FString& Body)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(BackendUrl + Path);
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
	const FString LocalAddress = FindLocalAddressToward(BackendUrl);
	if (!LocalAddress.IsEmpty())
	{
		Body->SetStringField(TEXT("local_address"), LocalAddress);
	}
	UE_LOG(LogTemp, Warning, TEXT("[BACKEND] registering, local address %s"), *LocalAddress);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequest(TEXT("POST"), TEXT("/servers/register"), ToJson(Body));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, Name](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		const TSharedPtr<FJsonObject> Json = ParseObject(Response);
		if (!bOk || !Json.IsValid() || !Json->TryGetStringField(TEXT("id"), ServerId))
		{
			SetStatus(FString::Printf(TEXT("Could not register with backend %s (is it running?)"), *BackendUrl));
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
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequest(TEXT("POST"), FString::Printf(TEXT("/servers/%s/heartbeat"), *ServerId), ToJson(Body));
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
		MakeRequest(TEXT("POST"), FString::Printf(TEXT("/servers/%s/unregister"), *ServerId), ToJson(Body))->ProcessRequest();
		ServerId.Empty();
	}
}

// ---------------------------------------------------------------- player

void UFPSBackendSubsystem::RefreshServers()
{
	SetStatus(TEXT("Fetching server list..."));
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = MakeRequest(TEXT("GET"), TEXT("/servers"));
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		TArray<TSharedPtr<FJsonValue>> List;
		if (!bOk || !Response.IsValid() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), List))
		{
			SetStatus(FString::Printf(TEXT("Backend %s not reachable"), *BackendUrl));
			return;
		}
		Servers.Reset();
		for (const TSharedPtr<FJsonValue>& Value : List)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			if (!Obj.IsValid())
			{
				continue;
			}
			FBackendServerEntry& Entry = Servers.AddDefaulted_GetRef();
			Entry.Name = Obj->GetStringField(TEXT("name"));
			Entry.Address = Obj->GetStringField(TEXT("address"));
			Entry.Port = Obj->GetIntegerField(TEXT("port"));
			Entry.Map = Obj->GetStringField(TEXT("map"));
			Entry.Players = Obj->GetIntegerField(TEXT("players"));
			Entry.MaxPlayers = Obj->GetIntegerField(TEXT("max_players"));
		}
		ServersTime = FPlatformTime::Seconds();
		SetStatus(Servers.Num() > 0 ? FString::Printf(TEXT("%d server(s) - type JoinServer <number>"), Servers.Num()) : TEXT("No servers running"));
	});
	Request->ProcessRequest();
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
