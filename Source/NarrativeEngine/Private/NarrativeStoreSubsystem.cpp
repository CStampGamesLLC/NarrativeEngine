#include "NarrativeStoreSubsystem.h"

#include "NarrativeEntityComponent.h"
#include "NarrativeStaticData.h"
#include "NarrativeSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarNarrativeSeed(
		TEXT("db.Narrative.Seed"),
		static_cast<int32>(FNarrativeCampaign::DefaultSeed),
		TEXT("Seed for keyed narrative randomness, read when a campaign starts. The same seed and inputs replay the same stances."),
		ECVF_Default);
}

#pragma region Views
bool FNarrativeViewRegistry::Bind(const FNarrativeEntityId& Id, AActor& View)
{
	if (!Id.IsValid())
	{
		return false;
	}
	if (const TWeakObjectPtr<AActor>* Bound = ByEntity.Find(Id); Bound && Bound->IsValid() && Bound->Get() != &View)
	{
		return false;
	}

	if (const FNarrativeEntityId* Previous = ByActor.Find(&View); Previous && *Previous != Id)
	{
		ByEntity.Remove(*Previous);
	}

	ByEntity.Add(Id, &View);
	ByActor.Add(&View, Id);
	++Generation;
	return true;
}

void FNarrativeViewRegistry::Unbind(const FNarrativeEntityId& Id, const AActor& View)
{
	if (const TWeakObjectPtr<AActor>* Bound = ByEntity.Find(Id); Bound && Bound->Get() == &View)
	{
		ByEntity.Remove(Id);
	}
	if (const FNarrativeEntityId* Current = ByActor.Find(&View); Current && *Current == Id)
	{
		ByActor.Remove(&View);
	}
	++Generation;
}

AActor* FNarrativeViewRegistry::FindView(const FNarrativeEntityId& Id) const
{
	const TWeakObjectPtr<AActor>* Bound = ByEntity.Find(Id);
	return Bound ? Bound->Get() : nullptr;
}

FNarrativeEntityId FNarrativeViewRegistry::FindEntity(const AActor* View) const
{
	const FNarrativeEntityId* Id = View ? ByActor.Find(View) : nullptr;
	return Id ? *Id : FNarrativeEntityId();
}

void FNarrativeViewRegistry::Reset()
{
	ByEntity.Reset();
	ByActor.Reset();
	++Generation;
}
#pragma endregion

void FNarrativeStore::Reset(uint64 Seed)
{
	Campaign.Reset(Seed);
	const int32 Registered = RegisterUnknownViews();
	UE_LOG(LogNarrativeTrace, Log, TEXT("Campaign reset from seed %llu; %d bound views registered again."), Seed, Registered);
	OnReset.Broadcast();
}

bool FNarrativeStore::ImportCheckpoint(const TArray<uint8>& Bytes, FString& Error, uint64 ExpectedCheckpointId)
{
	const bool bImported = Campaign.ImportCheckpoint(Bytes, Error, ExpectedCheckpointId);
	if (!bImported)
	{
		return false;
	}

	// A save older than an entity (a prop given a narrative entity since) doesn't hold it, though its view is bound.
	const int32 Registered = RegisterUnknownViews();
	if (Registered > 0)
	{
		UE_LOG(LogNarrativeTrace, Log, TEXT("Checkpoint loaded; %d bound views the save didn't know were registered."), Registered);
	}

	return true;
}

int32 FNarrativeStore::RegisterUnknownViews()
{
	// In id order, so the same views make the same campaign however the registry was filled.
	TArray<FNarrativeEntityId> Bound;
	Views.GetViews().GetKeys(Bound);
	Bound.Sort();

	int32 Registered = 0;
	for (const FNarrativeEntityId& Id : Bound)
	{
		// Known already: a saved record is kept exactly as saved.
		const FNarrativeEntityRecord* Known = Campaign.FindEntity(Id);
		if (Known)
		{
			continue;
		}

		const AActor* View = Views.FindView(Id);
		if (!IsValid(View))
		{
			continue;
		}

		const UNarrativeEntityComponent* Entity = View->FindComponentByClass<UNarrativeEntityComponent>();
		if (!IsValid(Entity))
		{
			continue;
		}

		const UNarrativeEntityDef* Def = Entity->EntityDef.Get();
		if (!Def)
		{
			continue;
		}

		Campaign.RegisterEntity(Id, *Def);
		++Registered;
	}

	return Registered;
}

void UNarrativeStoreSubsystem::ResetStore(const UObject* WorldContext, uint64 Seed)
{
	if (FNarrativeStore* Store = Find(WorldContext))
	{
		Store->Reset(Seed != 0 ? Seed : GetConfiguredSeed());
	}
}

FNarrativeStore* UNarrativeStoreSubsystem::Find(const UObject* WorldContext)
{
	return FindHandle(WorldContext).Get();
}

FNarrativeStoreHandle UNarrativeStoreSubsystem::FindHandle(const UObject* WorldContext)
{
	FNarrativeStoreHandle Handle;
	UWorld* World = IsValid(GEngine) ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!IsValid(World))
	{
		return Handle;
	}

	if (UGameInstance* GameInstance = World->GetGameInstance())
	{
		if (UNarrativeStoreSubsystem* Subsystem = GameInstance->GetSubsystem<UNarrativeStoreSubsystem>())
		{
			Handle.Owner = Subsystem;
			Handle.Store = &Subsystem->Store;
			return Handle;
		}
	}

	if (UNarrativeSubsystem* Narrative = World->GetSubsystem<UNarrativeSubsystem>(); IsValid(Narrative))
	{
		Handle.Owner = Narrative;
		Handle.Store = &Narrative->GetLocalStore();
	}
	return Handle;
}

uint64 UNarrativeStoreSubsystem::GetConfiguredSeed()
{
	return static_cast<uint64>(static_cast<uint32>(CVarNarrativeSeed.GetValueOnGameThread()));
}

void UNarrativeStoreSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Store.Campaign.Reset(GetConfiguredSeed());
}

void UNarrativeStoreSubsystem::ResetCampaign(uint64 Seed)
{
	Store.Reset(Seed);
}
