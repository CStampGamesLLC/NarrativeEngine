// Fill out your copyright notice in the Description page of Project Settings.

#include "NarrativeSubsystem.h"
#include "NarrativeStoreSubsystem.h"
#include "Engine/StreamableManager.h"

#if WITH_EDITOR
#include "Engine/World.h"
#include "Misc/DataValidation.h"
#endif

static TAutoConsoleVariable<float> CVarNarrativeTelosStrength(
	TEXT("db.Narrative.TelosStrength"),
	0.1f,
	TEXT("Strength multiplier applied to narrative Telos acceleration.\n")
	TEXT("0 = no goal pull, 1 = default, >1 = aggressive convergence."),
	ECVF_Default
);

static TAutoConsoleVariable<int32> CVarNarrativeDecisionBudget(
	TEXT("db.Narrative.DecisionBudget"),
	4000,
	TEXT("Most stance decisions committed per frame. Work past it waits as measured lag; it is never skipped."),
	ECVF_Default
);

/* Narrative data boilerplate
 *
 * 1. Scan the asset registry for data asset types and cache FAssetData in `UNarrativeDataSubsystem::NarrativeAssetData` for lazy loading from data asset typename
 * 2. Call either:
 *		a. UNarrativeSubsystem::ForeachDataAsset<UMyAssetType>([&](const UMyAssetType& EntityDef) 
 *			as needed for iterating a class of assets
 *		b. UNarrativeSubsystem::GetDataAsset<UMyAssetType>(const FName& AssetName) 
 *			as needed for a particular asset
 * 3. NARRATIVE_DATA_HELPERS is used by any child of UNarrativeDataAsset to facilitate the following methods provided typename T:
 *		a. static TArray<FAssetData> GetAssetData()
 *		b. static TArray<TSoftObjectPtr<T>> GetLoadedAssets()
 */
/** The types assets are filed under. An asset is filed under every one it derives from. */
static TArray<UClass*> NarrativeAssetTypes()
{
	return {
		UNarrativeBasisVector::StaticClass(),
		UNarrativeEntityDef::StaticClass(),
		UNarrativeEventDef::StaticClass(),
		UNarrativeDialogDef::StaticClass(),
		UArchetypeDef::StaticClass(),
		UNarrativeSubjectDef::StaticClass(),
		UNarrativeFamilyDef::StaticClass(),
	};
}

void UNarrativeDataSubsystem::RegisterNarrativeAssets(FAssetRegistryModule& AssetRegistryModule)
{
	TArray<FSoftObjectPath> Paths;
	for (UClass* Type : NarrativeAssetTypes())
	{
		TArray<FAssetData> FoundAssets;
		AssetRegistryModule.Get().GetAssetsByClass(Type->GetClassPathName(), FoundAssets, true /* bSearchSubClasses */);
		for (const FAssetData& FoundAsset : FoundAssets)
		{
			NarrativeAssetData.AddUnique(GetTypeHash(Type), FoundAsset);
			Paths.AddUnique(FoundAsset.GetSoftObjectPath());
		}
	}
	UE_LOG(LogNarrativeTrace, Log, TEXT("Narrative catalog: %d assets found."), Paths.Num());
	if (Paths.IsEmpty())
	{
		return;
	}

	// Engine subsystem startup precedes the global Asset Manager. World initialization needs the full
	// catalog, so wait here for this batch and pin it before gameplay can query it.
	FStreamableManager StartupLoader;
	const TSharedPtr<FStreamableHandle> Batch = StartupLoader.RequestAsyncLoad(Paths);
	if (Batch)
	{
		Batch->WaitUntilComplete();
	}
	for (const FSoftObjectPath& Path : Paths)
	{
		PinAsset(Cast<UNarrativeDataAsset>(Path.ResolveObject()));
	}
	++CatalogRevision;
}

void UNarrativeDataSubsystem::RegisterAsset(UNarrativeDataAsset* InAsset)
{
	if (!IsValid(InAsset))
	{
		return;
	}

	// Drop any earlier filing first, so registering twice never deals the same card twice.
	UnregisterAsset(InAsset);
	const FAssetData Data(InAsset);
	bool bFiled = false;
	for (UClass* Type : NarrativeAssetTypes())
	{
		if (InAsset->IsA(Type))
		{
			NarrativeAssetData.Add(GetTypeHash(Type), Data);
			bFiled = true;
		}
	}
	if (bFiled)
	{
		PinAsset(InAsset);
		++CatalogRevision;
	}
}

bool UNarrativeDataSubsystem::UnregisterAsset(const UNarrativeDataAsset* InAsset)
{
	if (!InAsset)
	{
		return false;
	}

	bool bFiled = false;
	const FSoftObjectPath Path(InAsset);
	for (auto It = NarrativeAssetData.CreateIterator(); It; ++It)
	{
		if (It.Value().GetSoftObjectPath() == Path)
		{
			It.RemoveCurrent();
			bFiled = true;
		}
	}
	bFiled |= LoadedNarrativeAssets.RemoveAll([InAsset](const TObjectPtr<UNarrativeDataAsset>& Pinned) { return Pinned == InAsset; }) > 0;
	for (auto It = NamedAssetCache.CreateIterator(); It; ++It)
	{
		if (It.Value() == InAsset) { It.RemoveCurrent(); }
	}
	if (bFiled)
	{
		++CatalogRevision;
	}
	return bFiled;
}

void UNarrativeDataSubsystem::OnAssetRegistryReady()
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	RegisterNarrativeAssets(AssetRegistryModule);
}

void UNarrativeDataSubsystem::InitializeNarrativeAssetData()
{
	// 1. Get the Asset Registry module
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
	if (AssetRegistry.IsLoadingAssets() || AssetRegistry.IsGathering())
	{
		AssetRegistry.OnFilesLoaded().AddUObject(this, &UNarrativeDataSubsystem::OnAssetRegistryReady);
		// Optionally kick search if needed:
		if (!AssetRegistry.IsSearchAllAssets())
		{
			AssetRegistry.SearchAllAssets(/*bSynchronousSearch=*/false);
		}
		return;
	}

	RegisterNarrativeAssets(AssetRegistryModule);
	if (!GIsEditor)
	{
		// An uncooked game (-game) can get here before its scan has started: the registry is idle but knows few assets or
		// none. File the rest when the scan ends, or cards and quests are missing for the whole session.
		AssetRegistry.OnFilesLoaded().AddUObject(this, &UNarrativeDataSubsystem::OnAssetRegistryReady);
	}
}

void UNarrativeDataSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	InitializeNarrativeAssetData();
}

void UNarrativeDataSubsystem::PinAsset(UNarrativeDataAsset* InAsset)
{
	if (IsValid(InAsset))
	{
		LoadedNarrativeAssets.AddUnique(InAsset);
		NamedAssetCache.Emplace(InAsset->GetFName(), InAsset);
	}
}

FPrimaryAssetId UNarrativeDataAsset::GetPrimaryAssetId() const
{
	return FPrimaryAssetId{"NarrativeData", GetFName()};
}

#pragma region Setup
void UNarrativeSubsystem::RegisterEntity(const UNarrativeEntityDef& InEntityDef)
{
	if (Scene.Entities.Contains(InEntityDef))
	{
		return;
	}

	Scene.Entities.Emplace(InEntityDef);
}

FNarrativeEntityInstance* UNarrativeSubsystem::FindEntity(const UNarrativeEntityDef& InEntityDef)
{
	// Not a set lookup: hashing the key would mean building a whole instance from the definition,
	// which loads and rebases the entire basis. A scene holds tens of entities, so scan by name.
	const FName EntityName = InEntityDef.GetFName();
	for (FNarrativeEntityInstance& Entity : Scene.Entities)
	{
		if (Entity.Name == EntityName)
		{
			return &Entity;
		}
	}
	return nullptr;
}

TStatId UNarrativeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UNarrativeSubsystem, STATGROUP_Tickables);
}

void UNarrativeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UNarrativeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	InitEntities();
}

void UNarrativeSubsystem::InitEntities()
{
	ForeachDataAsset<UNarrativeEntityDef>([this](const UNarrativeEntityDef& EntityDef)
	{
		FSetElementId EntityId = Scene.Entities.Add(FNarrativeEntityInstance{EntityDef});
		FNarrativeEntityInstance& Entity = Scene.Entities[EntityId];
		
		// Telos is where the entity tends to drift (this is the effective inertial force of the entity)
		// The Telos of an Acorn is to move into its reality vector as a tree; it's stubborness. 
		// The state vectors this tends towards can affect behaviors, gameplay, aesthetics, etc.
		Entity.Telos = Entity.Position;
		// Zero out velocity (which is derived from old - new positions). 
		Entity.OldPosition = Entity.Position;
	});
}

// Acceleration = Force / Mass
void UNarrativeSubsystem::CalculateAcceleration(FNarrativeEntityInstance& Entity, float DeltaTime)
{
	if (!ensure(Entity.Asset.IsValid()))
	{
		return;
	}

	FVectorND ForceSum(Entity.Position.GetBasis());

	// External forces (again: these are "forces" unless you handle impulse semantics elsewhere)
	for (const FVectorND& F : Entity.QueuedImpulseForces)
	{
		ForceSum += F;
	}
	Entity.QueuedImpulseForces.Reset();

	if (DeltaTime > KINDA_SMALL_NUMBER)
	{
		// Verlet velocity estimate
		const FVectorND Velocity = (Entity.Position - Entity.OldPosition) / DeltaTime;

		// Immutable "telos direction" (preferred direction of motion)
		const FVectorND TelosDir = Entity.Telos.GetSafeNormal();
		if (TelosDir.LengthSquared() > 0.f)
		{
			// Decompose velocity into parallel/perp relative to TelosDir
			const float VParallelMag = Velocity.Dot(TelosDir);
			const FVectorND VParallel = TelosDir * VParallelMag;
			const FVectorND VPerp = Velocity - VParallel;

			// 1) Rigidity: damp perpendicular motion (makes it "want" to move along Telos)
			const float Rigidity = FMath::Max(0.f, Entity.Asset->Rigidity);
			ForceSum += VPerp * (-Rigidity);

			// 2) Drift: constant push along Telos (the "tends to drift" part)
			const float Drift = Entity.Asset->Drift; // can be +/- to reverse
			ForceSum += TelosDir * Drift;
		}

		// Optional generic damping (overall)
		const float Damping = FMath::Max(0.f, Entity.Asset->Damping);
		ForceSum += Velocity * (-Damping);
	}

	const float Mass = FMath::Max(Entity.Asset->Mass, 1.f);
	// A force may introduce an axis absent from the original entity definition.
	if (!Entity.Position.HasSameBasis(ForceSum))
	{
		Entity.Position = Entity.Position.Rebased(ForceSum.GetBasis());
		Entity.OldPosition = Entity.OldPosition.Rebased(ForceSum.GetBasis());
	}
	Entity.Acceleration = ForceSum / Mass;
}
#pragma endregion

#pragma region Runtime
void UNarrativeSubsystem::SimulateEntities(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UNarrativeSubsystem::SimulateEntities)
	
	// Tick at a steady 60hz to prevent weird jumps/artifacts from odd DT values
	FixedStepAccumulator += DeltaTime;

	const int32 StepsThisFrame = FMath::Min(
		FMath::FloorToInt32(FixedStepAccumulator / FixedStepSize),
		MaxFixedStepsPerFrame);
	FixedStepAccumulator -= StepsThisFrame * FixedStepSize;

	// Drop the backlog rather than carry it: otherwise a slow frame buys more substeps and the
	// next frame is slower still.
	const float MaxCarriedBacklog = MaxFixedStepsPerFrame * FixedStepSize;
	if (FixedStepAccumulator > MaxCarriedBacklog)
	{
		FixedStepAccumulator = 0.f;
	}

	for (int32 Step = 0; Step < StepsThisFrame; ++Step)
	{
		for (FNarrativeEntityInstance& Entity : Scene.Entities)
		{
			// Accumulate forces
			CalculateAcceleration(Entity, FixedStepSize);
		
			// Simulate movement & forces 
			VerletIntegrate(Entity, FixedStepSize);
		
			// Broadcast to listeners
			BroadcastEntityDelta(Entity, FixedStepSize);
		}
	}
}

void UNarrativeSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UNarrativeSubsystem::Tick)
	
	Super::Tick(DeltaTime);

	// Narrative time is game time (TDD Pattern 3): slow motion and the dialog soft-pause slow minds
	// with their bodies, and pause stops both. DeltaTime is already the world's dilated delta.
	Scene.Tick(DeltaTime);

	if (!bModelActive)
	{
		SimulateEntities(DeltaTime);
		return;
	}

	// Model presets freeze every valuation position at its authored value (TDD Pattern 24); the
	// campaign's minds decide on the game-time clock instead.
	if (FNarrativeStore* Store = UNarrativeStoreSubsystem::Find(this))
	{
		Store->Campaign.Advance(DeltaTime);
		Store->Campaign.Pump(FMath::Max(1, CVarNarrativeDecisionBudget.GetValueOnGameThread()));
	}
}

void UNarrativeSubsystem::SetModelActive(bool bInModelActive)
{
	bModelActive = bInModelActive;
}

FNarrativeStore& UNarrativeSubsystem::GetLocalStore()
{
	if (!LocalStore)
	{
		LocalStore = MakeUnique<FNarrativeStore>();
		LocalStore->Campaign.Reset(UNarrativeStoreSubsystem::GetConfiguredSeed());
	}
	return *LocalStore;
}

void UNarrativeSubsystem::ForeachEntity(UWorld* InWorld, TFunction<void(FNarrativeEntityInstance&)> Callback)
{
	UNarrativeSubsystem* NarrativeSubsystem = InWorld->GetSubsystem<UNarrativeSubsystem>();
	if (!ensure(IsValid(InWorld)))
	{
		return;
	}

	for (FNarrativeEntityInstance& Entity : NarrativeSubsystem->Scene.Entities)
	{
		Callback(Entity);
	}
}

// Verlet integration step - in effect, this is the core runtime for the partical physics simulation of narrative entities
void UNarrativeSubsystem::VerletIntegrate(FNarrativeEntityInstance& Entity, double DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UNarrativeSubsystem::VerletIntegrate)
	
	if (!ensure(Entity.Position.HasSameBasis(Entity.OldPosition) && Entity.Position.HasSameBasis(Entity.Acceleration)))
	{
		return;
	}

	for (int i = 0; i < Entity.Position.Num(); ++i)
	{
		// Verlet position update
		const float Velocity = Entity.Position[i] - Entity.OldPosition[i];
		const float Acceleration = Entity.Acceleration[i];
		const float NewPosition = Entity.Position[i] + Velocity + Acceleration * DeltaTime * DeltaTime;

		// Update previous position for the next iteration
		Entity.OldPosition[i] = Entity.Position[i];
		Entity.Position[i] = NewPosition;
		
		// Reset acceleration
		Entity.Acceleration[i] = 0.f;
	}
}

void UNarrativeSubsystem::BroadcastEntityDelta(FNarrativeEntityInstance& Entity, const float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UNarrativeSubsystem::BroadcastEntityDelta)
	
	FOnLocationChangeDelegate* ChangeDelegate = OnLocationChangeDelegates.Find(Entity.Asset.Get());
	if (!ChangeDelegate)
	{
		return;
	}
	
	// Delta check time
	Entity.EntityDeltaBroadcastTimer += DeltaTime;
	const bool bTimerIntervalElapsed = Entity.EntityDeltaBroadcastTimer >= EntityDeltaBroadcastInterval;
		
	// Delta check distance
	const float DistanceDelta = Entity.Position.Distance(Entity.LastBroadcastPosition);
	const bool bSufficientDistance =  DistanceDelta > EntityDistanceBroadcastThreshold;
		
	// Broadcast
	if (bTimerIntervalElapsed || bSufficientDistance)
	{
		Entity.LastBroadcastPosition = Entity.Position;
		Entity.EntityDeltaBroadcastTimer = 0.f;
		ChangeDelegate->Broadcast(Entity.Position);
	}
}
#pragma endregion

#pragma region Live Authoring
#if WITH_EDITOR
void UNarrativeSubsystem::SyncEntityFromAsset(const UNarrativeEntityDef& InEntityDef)
{
	if (!GEngine || !InEntityDef.StartingCoordinates.IsValid())
	{
		return;
	}

	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType != EWorldType::PIE)
		{
			continue;
		}
		UWorld* World = Context.World();
		UNarrativeSubsystem* Subsystem = IsValid(World) ? World->GetSubsystem<UNarrativeSubsystem>() : nullptr;
		FNarrativeEntityInstance* Entity = Subsystem ? Subsystem->FindEntity(InEntityDef) : nullptr;
		if (!Entity)
		{
			continue;
		}

		// Seeded the way InitEntities seeds it: the authored point, at rest, telos pointing there.
		// Rebasing onto the live basis keeps any axis a force introduced after the session began.
		Entity->Position = InEntityDef.StartingCoordinates.Rebased(Entity->Position.GetBasis());
		Entity->OldPosition = Entity->Position;
		Entity->Acceleration = FVectorND(Entity->Position.GetBasis());
		Entity->Telos = Entity->Position;
		Entity->LastBroadcastPosition = Entity->Position;
		Entity->EntityDeltaBroadcastTimer = 0.f;
		Entity->Mass = InEntityDef.Mass;
		Entity->QueuedImpulseForces.Reset();

		// Gameplay hears about the move now rather than at the next broadcast interval, which is
		// the whole point of authoring against a running session.
		if (FOnLocationChangeDelegate* ChangeDelegate = Subsystem->OnLocationChangeDelegates.Find(Entity->Asset.Get()))
		{
			ChangeDelegate->Broadcast(Entity->Position);
		}
	}
}

void UNarrativeSubsystem::RefreshCampaignsFromAsset(const UNarrativeEntityDef& InEntityDef)
{
	if (!GEngine)
	{
		return;
	}

	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		UWorld* World = Context.World();
		if (Context.WorldType != EWorldType::PIE || !IsValid(World))
		{
			continue;
		}

		if (FNarrativeStore* Store = UNarrativeStoreSubsystem::Find(World))
		{
			Store->Campaign.RefreshFromTemplate(InEntityDef);
		}
	}
}
#endif
#pragma endregion

// Runtime: the dealer, legality and lints call these in every build, so they stay outside WITH_EDITOR.
#pragma region Dialog Card Policy
bool FNarrativeRepertoire::Grants(const UNarrativeDialogDef& Card) const
{
	const FSoftObjectPath Path(&Card);
	auto Lists = [&Path](const TArray<TSoftObjectPtr<UNarrativeDialogDef>>& Cards)
	{
		return Cards.ContainsByPredicate([&Path](const TSoftObjectPtr<UNarrativeDialogDef>& Entry) { return Entry.ToSoftObjectPath() == Path; });
	};
	if (Lists(DeniedCards))
	{
		return false;
	}
	if (Lists(GrantedCards))
	{
		return true;
	}

	const bool bFamilyGranted = Card.Family.IsValid() && GrantedFamilies.HasTagExact(Card.Family);
	if (bExplicitOnly)
	{
		return bFamilyGranted;
	}
	if (Card.Family.IsValid() && DeniedFamilies.HasTagExact(Card.Family))
	{
		return false;
	}
	// D3: everything is in the voice by default except a mechanic, which needs its family granted.
	return !Card.IsMechanic() || bFamilyGranted;
}

namespace
{
	bool HasTagUnder(const FGameplayTagContainer& Tags, const TCHAR* Prefix)
	{
		for (const FGameplayTag& Tag : Tags)
		{
			if (Tag.ToString().StartsWith(Prefix))
			{
				return true;
			}
		}
		return false;
	}
}

#if WITH_EDITOR
EDataValidationResult UNarrativeDialogDef::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	const uint32 ErrorsBefore = Context.GetNumErrors();
	NarrativeRequirements::ValidateJudgedNow(Requirements, Context, TEXT("Requirements"));
	const bool bClaims = GetOutcomePolicy() == ENarrativeOutcomePolicy::Claim;
	if (bClaims)
	{
		const bool bAboutDeed = NarrativeRequirements::AnyRefersToDeed(Requirements);
		if (!bAboutDeed)
		{
			Context.AddError(NSLOCTEXT("NarrativeDialogDef", "ClaimAboutNothing", "A Claim card needs a requirement about a deed (Accused Of Deed, Knows Deed): without one there is nothing it claims, and it is never legal."));
		}

		const bool bBlames = ClaimedDoer == ENarrativeClaimedDoer::SomeoneElse;
		if (bBlames && BlamedGroup.IsNull())
		{
			Context.AddError(NSLOCTEXT("NarrativeDialogDef", "ClaimBlamesNoOne", "A Claim card that blames someone else needs its Blamed Group: an entity definition or a faction."));
		}
	}

	if (Context.GetNumErrors() > ErrorsBefore)
	{
		Result = EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

TConstArrayView<FNarrativeMechanic> FNarrativeMechanic::All()
{
	using P = ENarrativeOutcomePolicy;
	// EndDialog last: any mechanic's card may also close the drawer, and its outcome is still the mechanic's.
	static const FNarrativeMechanic Mechanics[] = {
		{TEXT("GiveItem"), P::Gift, TEXT("Dialog.Family.Item.Give"), TEXT("gift")},
		{TEXT("Recruit"), P::Recruit, TEXT("Dialog.Family.Recruit"), TEXT("recruit")},
		{TEXT("RequestItem"), P::RequestItem, TEXT("Dialog.Family.Item.Request"), TEXT("item request")},
		{TEXT("EndDuel"), P::EndDuel, TEXT("Dialog.Family.Duel.Yield"), TEXT("end duel")},
		{TEXT("Duel"), P::Duel, TEXT("Dialog.Family.Duel"), TEXT("duel")},
		{TEXT("Quest"), P::Quest, nullptr, TEXT("quest")},
		{TEXT("Reason"), P::Reason, TEXT("Dialog.Family.Reason"), TEXT("reason")},
		// Owning up, blaming and denying are different ideas: any family may claim.
		{TEXT("Claim"), P::Claim, nullptr, TEXT("claim"), true},
		{TEXT("SeeWares"), P::SeeWares, TEXT("Dialog.Family.SeeWares"), TEXT("see wares")},
		{TEXT("Spare"), P::Spare, TEXT("Dialog.Family.Spare"), TEXT("spare")},
		{TEXT("Feed"), P::Feed, TEXT("Dialog.Family.Item.Feed"), TEXT("feed")},
		{TEXT("EndDialog"), P::Farewell, TEXT("Dialog.Family.Depart"), TEXT("farewell")},
	};
	return Mechanics;
}

const FNarrativeMechanic* FNarrativeMechanic::FindByTag(const FString& TagName)
{
	FString Tag;
	if (!TagName.Split(TagPrefix, nullptr, &Tag))
	{
		return nullptr;
	}

	return All().FindByPredicate([&Tag](const FNarrativeMechanic& Mechanic)
	{
		return Tag == Mechanic.Tag;
	});
}

const TCHAR* LexToString(ENarrativeOutcomePolicy Policy)
{
	const FNarrativeMechanic* Found = FNarrativeMechanic::All().FindByPredicate([Policy](const FNarrativeMechanic& Mechanic)
	{
		return Mechanic.Policy == Policy;
	});
	return Found ? Found->Name : TEXT("line");
}

double FNarrativeMindSheet::GetGate(FName Gate, double Default) const
{
	const FGameplayTag GateTag = FGameplayTag::RequestGameplayTag(Gate, /*ErrorIfNotFound*/ false);
	const float* Authored = Gates.Find(GateTag);
	return Authored ? *Authored : Default;
}

bool UNarrativeDialogDef::IsMechanic() const
{
	return HasTagUnder(AbilityTags, FNarrativeMechanic::TagPrefix);
}

ENarrativeOutcomePolicy UNarrativeDialogDef::GetOutcomePolicy() const
{
	if (OutcomePolicy != ENarrativeOutcomePolicy::Auto)
	{
		return OutcomePolicy;
	}

	if (!IsMechanic())
	{
		return ENarrativeOutcomePolicy::Line;
	}

	for (const FNarrativeMechanic& Mechanic : FNarrativeMechanic::All())
	{
		const FString Prefix = FString(FNarrativeMechanic::TagPrefix) + Mechanic.Tag;
		if (HasTagUnder(AbilityTags, *Prefix))
		{
			return Mechanic.Policy;
		}
	}

	return ENarrativeOutcomePolicy::Line;
}

const UNarrativeFamilyDef* UNarrativeFamilyDef::Find(const FGameplayTag& Family)
{
	if (!Family.IsValid())
	{
		return nullptr;
	}
	const UNarrativeFamilyDef* Found = nullptr;
	for (const TSoftObjectPtr<UNarrativeFamilyDef>& Asset : GetLoadedAssets())
	{
		if (Asset.IsValid() && Asset->Family == Family)
		{
			// Two assets for one family is a lint (L10); the first by path wins, so the answer is stable.
			if (!Found || Asset->GetPathName() < Found->GetPathName())
			{
				Found = Asset.Get();
			}
		}
	}
	return Found;
}
#pragma endregion

#pragma region Live Authoring Hooks
#if WITH_EDITOR
void UNarrativeEntityDef::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);

	// Only the authored point is pushed to the legacy integrator. Mass, drift, rigidity and damping
	// are read off the asset on every simulation step, so editing those already takes effect.
	if (Event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UNarrativeEntityDef, StartingCoordinates))
	{
		UNarrativeSubsystem::SyncEntityFromAsset(*this);
	}

	// Minds copy their sheet, mask, mass and position into the campaign, so every edit re-syncs them.
	UNarrativeSubsystem::RefreshCampaignsFromAsset(*this);
}

void UNarrativeEntityDef::PostEditUndo()
{
	Super::PostEditUndo();

	// Undo restores the whole object at once, so there is no changed property to narrow this down.
	UNarrativeSubsystem::SyncEntityFromAsset(*this);
	UNarrativeSubsystem::RefreshCampaignsFromAsset(*this);
}
#endif
#pragma endregion
