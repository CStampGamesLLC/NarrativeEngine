#include "NarrativeCampaign.h"

#include "Algo/BinarySearch.h"
#include "NarrativeMath.h"
#include "NarrativeRng.h"
#include "NarrativeStaticData.h"
#include "Serialization/BufferArchive.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY(LogNarrativeTrace);

const TCHAR* LexToString(ENarrativeStance Stance)
{
	switch (Stance)
	{
	case ENarrativeStance::Hostile: return TEXT("Hostile");
	case ENarrativeStance::Friendly: return TEXT("Friendly");
	default: return TEXT("None");
	}
}

const TCHAR* LexToString(ENarrativeEventKind Kind)
{
	switch (Kind)
	{
	case ENarrativeEventKind::Line: return TEXT("Line");
	case ENarrativeEventKind::Gift: return TEXT("Gift");
	case ENarrativeEventKind::Attack: return TEXT("Attack");
	case ENarrativeEventKind::AttackAttempt: return TEXT("AttackAttempt");
	case ENarrativeEventKind::Death: return TEXT("Death");
	case ENarrativeEventKind::Encounter: return TEXT("Encounter");
	case ENarrativeEventKind::WarningSeen: return TEXT("WarningSeen");
	case ENarrativeEventKind::Silence: return TEXT("Silence");
	case ENarrativeEventKind::Departure: return TEXT("Departure");
	case ENarrativeEventKind::Claim: return TEXT("Claim");
	case ENarrativeEventKind::Deception: return TEXT("Deception");
	case ENarrativeEventKind::Confession: return TEXT("Confession");
	case ENarrativeEventKind::Report: return TEXT("Report");
	case ENarrativeEventKind::Mercy: return TEXT("Mercy");
	case ENarrativeEventKind::DuelOutcome: return TEXT("DuelOutcome");
	default: return TEXT("?");
	}
}

const TCHAR* LexToString(ENarrativeChannel Channel)
{
	switch (Channel)
	{
	case ENarrativeChannel::Participant: return TEXT("participant");
	case ENarrativeChannel::Addressed: return TEXT("addressed");
	case ENarrativeChannel::Overheard: return TEXT("overheard");
	case ENarrativeChannel::Seen: return TEXT("seen");
	default: return TEXT("?");
	}
}

const TCHAR* LexToString(ENarrativeClaimResult Result)
{
	switch (Result)
	{
	case ENarrativeClaimResult::None: return TEXT("None");
	case ENarrativeClaimResult::Caught: return TEXT("Caught");
	case ENarrativeClaimResult::Confirmed: return TEXT("Confirmed");
	case ENarrativeClaimResult::Believed: return TEXT("Believed");
	case ENarrativeClaimResult::Doubted: return TEXT("Doubted");
	case ENarrativeClaimResult::Told: return TEXT("Told");
	default: return TEXT("?");
	}
}

const TCHAR* LexToString(ENarrativeOrigin Origin)
{
	switch (Origin)
	{
	case ENarrativeOrigin::Autonomous: return TEXT("Autonomous");
	case ENarrativeOrigin::PlayerDirected: return TEXT("PlayerDirected");
	case ENarrativeOrigin::Forced: return TEXT("Forced");
	default: return TEXT("?");
	}
}

const TCHAR* LexToString(ENarrativeBeliefSource Source)
{
	switch (Source)
	{
	case ENarrativeBeliefSource::Relation: return TEXT("relation");
	case ENarrativeBeliefSource::RelationAndFirstImpression: return TEXT("relation + first impression");
	case ENarrativeBeliefSource::FirstImpression: return TEXT("first impression");
	case ENarrativeBeliefSource::Self: return TEXT("self");
	default: return TEXT("?");
	}
}

namespace
{
	/* Canonical order: (layer, producer, sequence). */
	bool PrecedesInTick(const FNarrativeEvent& A, const FNarrativeEvent& B)
	{
		if (A.CausalLayer != B.CausalLayer)
		{
			return A.CausalLayer < B.CausalLayer;
		}
		if (A.Producer != B.Producer)
		{
			return A.Producer < B.Producer;
		}
		return A.ProducerSequence < B.ProducerSequence;
	}

	template <typename ValueType>
	TArray<FNarrativeEntityId> SortedKeys(const TMap<FNarrativeEntityId, ValueType>& Map)
	{
		TArray<FNarrativeEntityId> Keys;
		Map.GetKeys(Keys);
		Keys.Sort();
		return Keys;
	}

	int64 ToIntervalTicks(float Seconds)
	{
		return FMath::Max<int64>(1, NarrativeTime::FromSeconds(Seconds));
	}

	void GatherOnMask(const FNarrativeMask& Mask, const FVectorND& Vector, TArray<double, TInlineAllocator<16>>& Out)
	{
		Out.Reset();
		for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Mask.Axes)
		{
			Out.Add(Vector.GetCoordinate(Axis));
		}
	}

	/* Every UPROPERTY of a leaf struct, as text: sheets and envelopes, whose fields grow with the model. */
	template <typename StructType>
	void WriteStructText(FArchive& Archive, const StructType& Value)
	{
		FString Text;
		StructType::StaticStruct()->ExportText(Text, &Value, nullptr, nullptr, PPF_None, nullptr);
		Archive << Text;
	}

	/* By axis identity, so a different storage order hashes the same; full precision. */
	void WriteVector(FArchive& Archive, const FVectorND& Vector)
	{
		// Basis and coordinates are parallel arrays; a corrupt vector can disagree on their length.
		TArray<TPair<FString, float>> Coordinates;
		const int32 Count = FMath::Min(Vector.Num(), Vector.GetBasis().Num());
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Coordinates.Emplace(Vector.GetBasis()[Index].ToSoftObjectPath().ToString(), Vector[Index]);
		}
		Coordinates.Sort([](const TPair<FString, float>& A, const TPair<FString, float>& B) { return A.Key < B.Key; });
		int32 Written = Coordinates.Num();
		Archive << Written;
		for (TPair<FString, float>& Coordinate : Coordinates)
		{
			Archive << Coordinate.Key << Coordinate.Value;
		}
	}

	void WriteMask(FArchive& Archive, const FNarrativeMask& Mask)
	{
		TArray<FString> Paths;
		for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Mask.Axes)
		{
			Paths.Add(Axis.ToSoftObjectPath().ToString());
		}
		Paths.Sort();
		Archive << Paths;
	}

	/* An empty axis entry is about nothing (lint L13); dropped so nothing downstream keys a coordinate by it. */
	FNarrativeMask WithoutNullAxes(const FNarrativeMask& Mask)
	{
		FNarrativeMask Out;
		for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Mask.Axes)
		{
			if (!Axis.IsNull())
			{
				Out.Axes.Add(Axis);
			}
		}
		return Out;
	}

	template <typename ElementType>
	TArray<ElementType> Sorted(const TSet<ElementType>& Set)
	{
		TArray<ElementType> Out = Set.Array();
		Out.Sort();
		return Out;
	}
}

bool FNarrativeEvent::IsDeed() const
{
	return Strength > 0.f && Kind != ENarrativeEventKind::Encounter && Kind != ENarrativeEventKind::WarningSeen && Kind != ENarrativeEventKind::Silence
		&& Kind != ENarrativeEventKind::Claim && Kind != ENarrativeEventKind::Report;
}

uint64 FNarrativeEvent::DeriveCompletionKey() const
{
	if (CompletionKey != 0)
	{
		return CompletionKey;
	}
	if (ActivationId == 0)
	{
		return 0;
	}
	uint64 Key = NarrativeRng::Mix((static_cast<uint64>(Producer) << 8) | static_cast<uint64>(Kind));
	Key = NarrativeRng::Mix(Key ^ ActivationId);
	Key = NarrativeRng::Mix(Key ^ NarrativeRng::KeyOf(Instigator));
	Key = NarrativeRng::Mix(Key ^ NarrativeRng::KeyOf(Target));
	return Key == 0 ? 1 : Key;
}

FNarrativeCampaign::FNarrativeCampaign(uint64 Seed)
{
	Reset(Seed);
}

void FNarrativeCampaign::Reset(uint64 Seed)
{
	const uint32 Generation = Header.StoreGeneration + 1;
	Header = FNarrativeCampaignHeader();
	Header.Seed = Seed;
	Header.StoreGeneration = Generation;
	Header.IdNamespace = static_cast<uint32>(NarrativeRng::Mix(Seed));
	Stats = FNarrativeCampaignStats();
	Clock.Reset();
	Entities.Reset();
	Minds.Reset();
	FactionBiases.Reset();
	Ingress.Reset();
	CommittedEventIds.Reset();
	Completions.Reset();
	CompletionOrder.Reset();
	Reserved.Reset();
	RecentEvents.Reset();
	StanceNotices.Reset();
	TellNotices.Reset();
	CommittedNotices.Reset();
	PartyNotices.Reset();
	DuelNotices.Reset();
	PredictionNotices.Reset();
	SubmissionNotices.Reset();
	Submissions.Reset();
	Mercies.Reset();
	DialogPairs.Reset();
	Roots.Reset();
	RootsByHolder.Reset();
	PlaceGraph = FNarrativePlaceGraph();
	ClosedDoors.Reset();
	ScheduledWork.Reset();
	TellSecond = -1;
	TellsThisSecond = 0;
	TellsUnderWay.Reset();
	TellsScheduled.Reset();
	Party = FNarrativePartyRecord();
	CurrentBeat = nullptr;
}

#pragma region Roots
bool FNarrativeCampaign::FormsRoot(const FNarrativeEvent& Fact)
{
	if (Fact.Outcome != ENarrativeOutcome::Completed)
	{
		return false;
	}

	switch (Fact.Kind)
	{
	case ENarrativeEventKind::Death:
	case ENarrativeEventKind::Gift:
	case ENarrativeEventKind::Departure:
	case ENarrativeEventKind::Deception:
	case ENarrativeEventKind::Confession:
		return true;
	default:
		return false;
	}
}

TConstArrayView<uint64> FNarrativeCampaign::GetHeldRoots(const FNarrativeEntityId& Holder) const
{
	const TArray<uint64>* Held = RootsByHolder.Find(Holder);
	if (!Held)
	{
		return TConstArrayView<uint64>();
	}

	return TConstArrayView<uint64>(*Held);
}

bool FNarrativeCampaign::IsProtectedDeed(const FNarrativeEvent& Fact, int64 Tick) const
{
	// Done by or to a party member: the roster's own history.
	const bool bByMember = IsPartyMember(Fact.Instigator);
	const bool bToMember = IsPartyMember(Fact.Target);
	if (bByMember || bToMember)
	{
		return true;
	}

	// Done by someone a witness is pinned to (a threat, a fellow member).
	for (const FNarrativeRecipient& Recipient : Fact.Recipients)
	{
		const FNarrativeMind* Mind = Minds.Find(Recipient.Id);
		if (!Mind)
		{
			continue;
		}

		if (Mind->IsPinned(Fact.Instigator, Tick))
		{
			return true;
		}
	}

	return false;
}

bool FNarrativeCampaign::IsProtectedFor(const FNarrativeMind& Mind, const FNarrativeEntityId& Instigator, const FNarrativeEntityId& Target, int64 Tick) const
{
	// Done to them, or by or to someone they are pinned to.
	if (Target == Mind.Observer)
	{
		return true;
	}

	if (Mind.IsPinned(Instigator, Tick))
	{
		return true;
	}

	const bool bHasTarget = Target.IsValid();
	if (!bHasTarget)
	{
		return false;
	}

	return Mind.IsPinned(Target, Tick);
}

bool FNarrativeCampaign::HasAccountRoom(const FNarrativeMind& Mind, const FNarrativeEntityId& Instigator, const FNarrativeEntityId& Target, int64 Tick) const
{
	const TArray<uint64>* Held = RootsByHolder.Find(Mind.Observer);
	const int32 HeldCount = Held ? Held->Num() : 0;
	const bool bHolderFull = HeldCount >= RootsPerHolderBudget;
	if (!bHolderFull)
	{
		return true;
	}

	// Past their budget a holder keeps only what touches someone they are pinned to.
	return IsProtectedFor(Mind, Instigator, Target, Tick);
}

int32 FNarrativeCampaign::DiscoverAftermath(const FNarrativeEntityId& Holder, const FNarrativeEntityId& Target, float Confidence)
{
	if (!Holder.IsValid() || !Target.IsValid())
	{
		return 0;
	}

	// Only a living mind learns anything.
	const FNarrativeMind* Mind = Minds.Find(Holder);
	if (!Mind)
	{
		return 0;
	}

	const FNarrativeEntityRecord* Record = Entities.Find(Holder);
	if (!Record || Record->LifeState == ENarrativeLifeState::Dead)
	{
		return 0;
	}

	// The deaths of Target they hold no account of, oldest first, so a budget that fills part way keeps the same ones
	// whatever order the store iterates in.
	TArray<uint64, TInlineAllocator<4>> Unknown;
	for (const TPair<uint64, FNarrativeRoot>& Pair : Roots)
	{
		const FNarrativeRootPayload& Payload = Pair.Value.Payload;
		const bool bDeathOfTarget = Payload.Kind == ENarrativeEventKind::Death && Payload.Target == Target;
		if (!bDeathOfTarget)
		{
			continue;
		}

		const bool bKnown = Pair.Value.FindAccount(Holder) != nullptr;
		if (bKnown)
		{
			continue;
		}

		Unknown.Add(Pair.Key);
	}

	if (Unknown.IsEmpty())
	{
		return 0;
	}

	Unknown.Sort();

	const int64 Tick = Clock.GetHorizon();
	const float ClampedConfidence = FMath::Clamp(Confidence, 0.f, 1.f);
	int32 Formed = 0;
	for (const uint64 RootId : Unknown)
	{
		FNarrativeRoot& Root = Roots.FindChecked(RootId);
		const FNarrativeRootPayload& Payload = Root.Payload;
		const bool bRoom = HasAccountRoom(*Mind, Payload.Instigator, Payload.Target, Tick);
		if (!bRoom)
		{
			++Stats.RefusedAccounts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] %s keeps no account of '%s' from its aftermath: they already hold %d."), Tick, *Holder.ToShortString(), *Payload.Label, RootsPerHolderBudget);
			continue;
		}

		// What is left shows what was done, never who did it.
		FNarrativeAccount Account;
		Account.Holder = Holder;
		Account.Confidence = ClampedConfidence;
		Account.Source = ENarrativeAccountSource::Perceived;
		Account.Channel = ENarrativeChannel::Overheard;
		Account.Hops = 0;
		Account.LearnedTick = Tick;
		Account.RevisedTick = Tick;

		FNarrativeAccount& Added = AddAccount(Root, MoveTemp(Account));
		GiveNews(Added, DeedSalience(Root), Tick);
		++Formed;

		UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s comes upon the aftermath of '%s' (root %llu)."), Tick, *Holder.ToShortString(), *Payload.Label, RootId);
	}

	return Formed;
}

void FNarrativeCampaign::FormRoot(int64 Tick, const FNarrativeEvent& Fact)
{
	// A forgotten deed never forms again: the store commits an event once, however late it is reported again.
	if (Roots.Contains(Fact.EventId))
	{
		return;
	}

	// Past the budget only a protected deed is kept (TDD §9): nothing is dropped, new optional roots are refused.
	const bool bStoreFull = Roots.Num() >= RootBudget;
	if (bStoreFull)
	{
		const bool bProtected = IsProtectedDeed(Fact, Tick);
		if (!bProtected)
		{
			++Stats.RefusedRoots;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] Fact %llu (%s) forms no root: the store already holds %d."), Tick, Fact.EventId, *Fact.Label, RootBudget);
			return;
		}
	}

	FNarrativeRoot Root;
	Root.RootId = Fact.EventId;
	Root.FormedTick = Tick;

	FNarrativeRootPayload& Payload = Root.Payload;
	Payload.Kind = Fact.Kind;
	Payload.Origin = Fact.Origin;
	Payload.Outcome = Fact.Outcome;
	Payload.Instigator = Fact.Instigator;
	Payload.Causer = Fact.Causer;
	Payload.Target = Fact.Target;
	Payload.Subject = Fact.Subject;
	Payload.DefinitionId = Fact.DefinitionId;
	Payload.OccurrenceTick = Fact.OccurrenceTick;
	Payload.Place = Fact.Place;
	Payload.AboutRoot = Fact.AboutRoot;
	Payload.Strength = Fact.Strength;
	Payload.Stance = Fact.Stance;
	Payload.Location = Fact.Location;
	Payload.Mask = Fact.Mask;
	Payload.TargetMass = Fact.TargetMass;
	Payload.ValuationUnitId = Fact.ValuationUnitId;
	Payload.Label = Fact.Label;

	// An unblamed death names its victim as the instigator: no one answers for it.
	const bool bDeath = Fact.Kind == ENarrativeEventKind::Death;
	const bool bHasTarget = Fact.Target.IsValid();
	const bool bVictimIsInstigator = !bHasTarget || Fact.Target == Fact.Instigator;
	const bool bUnblamedDeath = bDeath && bVictimIsInstigator;
	if (!bUnblamedDeath)
	{
		Payload.Doer = Fact.Instigator;
	}

	// As the commit weighs it: the target's frozen mass, never below 1; 1 with no target.
	double TargetMass = 1.0;
	if (bHasTarget)
	{
		const double FrozenMass = static_cast<double>(Fact.TargetMass);
		TargetMass = FMath::Max(1.0, FrozenMass);
	}

	const double Strength = FMath::Abs(static_cast<double>(Fact.Strength));
	Root.Salience = static_cast<float>(Strength * TargetMass);

	// Who knows it: whoever perceived it, as the producer recorded them, then the doer, who knows what they did.
	// Empty recipients mean the participants alone.
	TArray<FNarrativeRecipient, TInlineAllocator<8>> Knowers;
	for (const FNarrativeRecipient& Recipient : Fact.Recipients)
	{
		AddKnower(Knowers, Recipient);
	}

	FNarrativeRecipient Doer;
	Doer.Id = Fact.Instigator;
	Doer.Channel = ENarrativeChannel::Participant;
	AddKnower(Knowers, Doer);
	if (Fact.Recipients.IsEmpty())
	{
		FNarrativeRecipient Target;
		Target.Id = Fact.Target;
		Target.Channel = ENarrativeChannel::Addressed;
		AddKnower(Knowers, Target);
	}

	for (const FNarrativeRecipient& Knower : Knowers)
	{
		// Only a living mind keeps an account: not an object, and not the dead (a death's victim is dead by now).
		const FNarrativeMind* Mind = Minds.Find(Knower.Id);
		if (!Mind)
		{
			continue;
		}

		const FNarrativeEntityRecord* Record = Entities.Find(Knower.Id);
		if (!Record || Record->LifeState == ENarrativeLifeState::Dead)
		{
			continue;
		}

		const bool bRoom = HasAccountRoom(*Mind, Fact.Instigator, Fact.Target, Tick);
		if (!bRoom)
		{
			++Stats.RefusedAccounts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] %s keeps no account of '%s': they already hold %d."), Tick, *Knower.Id.ToShortString(), *Fact.Label, RootsPerHolderBudget);
			continue;
		}

		FNarrativeAccount& Account = Root.Accounts.AddDefaulted_GetRef();
		Account.Holder = Knower.Id;
		// One who saw only what was done, not who did it, can't name the doer.
		if (Knower.bPerceivedDoer)
		{
			Account.BelievedDoer = Payload.Doer;
		}

		const float Confidence = FMath::Clamp(Knower.EvidenceWeight, 0.f, 1.f);
		Account.Confidence = Confidence;
		Account.Source = ENarrativeAccountSource::Perceived;
		Account.Channel = Knower.Channel;
		Account.Hops = 0;
		Account.LearnedTick = Tick;
		Account.RevisedTick = Tick;
	}

	// A deed no living mind knows can never be told: nothing to keep.
	if (Root.Accounts.IsEmpty())
	{
		return;
	}

	Root.Accounts.Sort([](const FNarrativeAccount& A, const FNarrativeAccount& B)
	{
		return A.Holder < B.Holder;
	});

	const uint64 RootId = Root.RootId;
	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] Root %llu '%s' formed: %d holders, salience %.2f."), Tick, RootId, *Fact.Label, Root.Accounts.Num(), Root.Salience);
	SetHorizon(Root, Tick);
	FNarrativeRoot& Added = Roots.Add(RootId, MoveTemp(Root));
	const double Salience = DeedSalience(Added);
	for (FNarrativeAccount& Account : Added.Accounts)
	{
		IndexHeldRoot(Account.Holder, RootId);
		GiveNews(Account, Salience, Tick);
	}
}

FNarrativeAccount& FNarrativeCampaign::AddAccount(FNarrativeRoot& Root, FNarrativeAccount&& Account)
{
	const FNarrativeEntityId Holder = Account.Holder;
	const int32 Index = Algo::LowerBoundBy(Root.Accounts, Holder, [](const FNarrativeAccount& Existing)
	{
		return Existing.Holder;
	});
	Root.Accounts.Insert(MoveTemp(Account), Index);
	IndexHeldRoot(Holder, Root.RootId);
	return Root.Accounts[Index];
}

double FNarrativeCampaign::ReadReportWeight(const FNarrativeEntityId& Listener, const FNarrativeEntityId& Teller, int32 Hops) const
{
	double Affinity = 0.0;
	const FNarrativeRelation* Relation = FindRelation(Listener, Teller);
	if (Relation)
	{
		Affinity = FMath::Clamp(Relation->Affinity, -1.0, 1.0);
	}

	const double Trust = (Affinity + 1.0) * 0.5;
	const double Decay = FMath::Pow(RetellingDecay, static_cast<double>(FMath::Max(0, Hops)));
	return ReportWeight * Trust * Decay;
}

FNarrativeEntityId FNarrativeCampaign::FindDeedTarget(const FNarrativeRoot& Root) const
{
	// Each is about a deed remembered before it, so this ends.
	const FNarrativeRoot* Deed = &Root;
	while (Deed->Payload.AboutRoot != 0)
	{
		const FNarrativeRoot* About = Roots.Find(Deed->Payload.AboutRoot);
		if (!About)
		{
			return FNarrativeEntityId();
		}

		Deed = About;
	}

	return Deed->Payload.Target;
}

bool FNarrativeCampaign::IsOfGroup(const FNarrativeEntityId& Entity, const FSoftObjectPath& Group) const
{
	if (Group.IsNull())
	{
		return false;
	}

	const FNarrativeEntityRecord* Record = Entities.Find(Entity);
	if (!Record)
	{
		return false;
	}

	if (Record->TemplateId == Group)
	{
		return true;
	}

	// The store knows factions by their asset's name.
	const FName FactionName(*Group.GetAssetName());
	return Record->Factions.Contains(FactionName);
}

bool FNarrativeCampaign::DoesAccountAgree(const FNarrativeAccount& Account, const FNarrativeTestimony& Said) const
{
	if (!Said.NamesDoer())
	{
		// "It wasn't me" is false only to one who blames the one saying it; word that names no one contradicts nothing.
		return !Said.bDenial || Account.BelievedDoer != Said.Step.Teller;
	}

	if (Said.NamedDoer.IsValid())
	{
		return Account.BelievedDoer == Said.NamedDoer;
	}

	if (Account.BelievedGroup == Said.NamedGroup)
	{
		return true;
	}

	// "The krugs did it", to one who saw a krug do it.
	return IsOfGroup(Account.BelievedDoer, Said.NamedGroup);
}

void FNarrativeCampaign::ReviseAccount(FNarrativeAccount& Account, const FNarrativeTestimony& Said)
{
	Account.SupersededDoer = Account.BelievedDoer;
	Account.SupersededGroup = Account.BelievedGroup;
	Account.SupersededConfidence = Account.Confidence;
	Account.SupersedingClaimId = Said.Step.ReportId;

	Account.BelievedDoer = Said.NamedDoer;
	Account.BelievedGroup = Said.NamedGroup;
	Account.Confidence = Said.Confidence;
	Account.Source = ENarrativeAccountSource::Told;
	Account.Teller = Said.Step.Teller;
	Account.Hops = Said.Step.Hops;
	Account.RevisedTick = Said.Step.ArrivedTick;
	++Account.Revision;
}

ENarrativeClaimResult FNarrativeCampaign::WeighWord(int64 Tick, const FNarrativeMind& Listener, FNarrativeRoot& Root, const FNarrativeTestimony& Said)
{
	const FNarrativeEntityId Holder = Listener.Observer;
	ENarrativeClaimResult Result = ENarrativeClaimResult::None;
	FNarrativeAccount* Account = Root.FindAccount(Holder);
	if (!Account)
	{
		const bool bRoom = HasAccountRoom(Listener, Root.Payload.Instigator, Root.Payload.Target, Tick);
		if (!bRoom)
		{
			++Stats.RefusedAccounts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] %s keeps no account of '%s' as told: they already hold %d."), Tick, *Holder.ToShortString(), *Root.Payload.Label, RootsPerHolderBudget);
			return ENarrativeClaimResult::None;
		}

		FNarrativeAccount Heard;
		Heard.Holder = Holder;
		Heard.BelievedDoer = Said.NamedDoer;
		Heard.BelievedGroup = Said.NamedGroup;
		Heard.Confidence = Said.Confidence;
		Heard.Source = ENarrativeAccountSource::Told;
		Heard.Channel = ENarrativeChannel::Addressed;
		Heard.Teller = Said.Step.Teller;
		Heard.Hops = Said.Step.Hops;
		Heard.LearnedTick = Tick;
		Heard.RevisedTick = Tick;
		Account = &AddAccount(Root, MoveTemp(Heard));
		Result = ENarrativeClaimResult::Told;
	}
	else
	{
		const bool bAgrees = DoesAccountAgree(*Account, Said);
		const bool bSurer = Said.Confidence > Account->Confidence;
		if (Account->SawDoer())
		{
			// Perception beats testimony (D16), however trusted the teller.
			return bAgrees ? ENarrativeClaimResult::Confirmed : ENarrativeClaimResult::Caught;
		}

		if (bAgrees)
		{
			// Heard again from someone they trust more: the same story, surer. The surest telling counts, never their sum: one
			// deed told twice is one deed. What they saw is as sure as it was, and "it wasn't me" fits a story about someone
			// else without backing it.
			const bool bWasTold = Account->Source == ENarrativeAccountSource::Told;
			const bool bCorroborates = bWasTold && Said.NamesDoer();
			if (bCorroborates && bSurer)
			{
				Account->Confidence = Said.Confidence;
				Account->RevisedTick = Tick;
				++Account->Revision;
			}

			return ENarrativeClaimResult::Confirmed;
		}

		const bool bTakesIt = !Account->NamesDoer() || bSurer;
		if (!bTakesIt)
		{
			Account->DoubtedClaimId = Said.Step.ReportId;
			return ENarrativeClaimResult::Doubted;
		}

		ReviseAccount(*Account, Said);
		Result = ENarrativeClaimResult::Believed;
	}

	// News to them, or a new version of it: how it reached them, and something to tell in turn.
	Root.Reports.Add(Said.Step);
	Account->ReportId = Said.Step.ReportId;

	// They have what its teller had to tell, a retelling fainter, or what they still had themselves if that is more.
	const double Learned = FMath::Min(DeedSalience(Root), static_cast<double>(Said.Salience)) * RetellingDecay;
	const double Kept = ReadSalience(*Account, Tick);
	GiveNews(*Account, FMath::Max(Learned, Kept), Tick);
	return Result;
}

void FNarrativeCampaign::ReconcileClaim(int64 Tick, FNarrativeEvent& Claim, double& OutWeight)
{
	const FNarrativeEntityId Listener = Claim.Target;
	const bool bToSelf = Listener == Claim.Instigator;
	const FNarrativeMind* Mind = Minds.Find(Listener);
	if (!Mind || bToSelf)
	{
		return;
	}

	const FNarrativeEntityRecord* Record = Entities.Find(Listener);
	if (!Record || Record->LifeState == ENarrativeLifeState::Dead)
	{
		return;
	}

	FNarrativeRoot* Root = Roots.Find(Claim.AboutRoot);
	if (!Root)
	{
		UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] Claim %llu (%s) is about deed %llu, which isn't remembered; it changes nothing."), Tick, Claim.EventId, *Claim.Label, Claim.AboutRoot);
		return;
	}

	// The affinity is the committed one, so the line this claim came with, and anything else this tick, can't change it.
	Claim.Hops = 1;
	FNarrativeTestimony Said = FNarrativeTestimony::FromWords(Claim, Tick);
	Said.bDenial = !Said.NamesDoer();
	OutWeight = ReadReportWeight(Listener, Claim.Instigator, Claim.Hops);
	Said.Confidence = static_cast<float>(OutWeight);
	Said.Salience = static_cast<float>(DeedSalience(*Root));
	const FNarrativeAccount* Spoken = Root->FindAccount(Claim.Instigator);
	if (Spoken)
	{
		Said.Step.ParentId = Spoken->ReportId;
		Said.Salience = static_cast<float>(ReadSalience(*Spoken, Tick));
	}

	Claim.ClaimResult = WeighWord(Tick, *Mind, *Root, Said);

	const bool bCaught = Claim.ClaimResult == ENarrativeClaimResult::Caught;
	const bool bOwnsUp = Claim.NamedDoer == Claim.Instigator;
	const bool bDoubted = Claim.ClaimResult == ENarrativeClaimResult::Doubted;
	if (bCaught)
	{
		// The card's J for being caught; a lie is done to the listener, as to a foe.
		Claim.Kind = ENarrativeEventKind::Deception;
		Claim.Stance = -1;
	}
	else if (bOwnsUp && !bDoubted)
	{
		// What the admission means is what its line meant, valued once: they share a valuation unit.
		Claim.Kind = ENarrativeEventKind::Confession;
		Claim.Strength = Claim.LineStrength;
		Claim.Stance = Claim.LineStance;
		if (Claim.LineValuationUnitId != 0)
		{
			Claim.ValuationUnitId = Claim.LineValuationUnitId;
		}
	}

	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s takes %s's word on '%s' (claim %llu, weight %.3f): %s."), Tick, *Listener.ToShortString(), *Claim.Instigator.ToShortString(),
		*Root->Payload.Label, Claim.EventId, Said.Confidence, LexToString(Claim.ClaimResult));
}

void FNarrativeCampaign::AddKnower(TArray<FNarrativeRecipient, TInlineAllocator<8>>& Knowers, const FNarrativeRecipient& Candidate)
{
	if (!Candidate.Id.IsValid())
	{
		return;
	}

	const bool bListed = Knowers.ContainsByPredicate([&Candidate](const FNarrativeRecipient& Existing)
	{
		return Existing.Id == Candidate.Id;
	});
	if (bListed)
	{
		return;
	}

	Knowers.Add(Candidate);
}

void FNarrativeCampaign::IndexHeldRoot(const FNarrativeEntityId& Holder, uint64 RootId)
{
	const FNarrativeRoot* Root = Roots.Find(RootId);
	if (!ensureMsgf(Root, TEXT("Indexing root %llu, which the store doesn't hold."), RootId))
	{
		return;
	}

	TArray<uint64>& Held = RootsByHolder.FindOrAdd(Holder);
	if (Held.Contains(RootId))
	{
		return;
	}

	// Oldest first: by the tick it formed, then by id. A fresh index and one rebuilt after a load agree, whatever order
	// the roots of one tick formed in. Walk back from the newest while the one before is newer than this root.
	int32 Index = Held.Num();
	while (Index > 0)
	{
		const uint64 Previous = Held[Index - 1];
		const bool bGoesBefore = IsHeldBefore(*Root, Previous);
		if (!bGoesBefore)
		{
			break;
		}

		--Index;
	}

	Held.Insert(RootId, Index);
}

bool FNarrativeCampaign::IsHeldBefore(const FNarrativeRoot& Root, uint64 OtherId) const
{
	const FNarrativeRoot* Other = Roots.Find(OtherId);
	int64 OtherFormed = 0;
	if (Other)
	{
		OtherFormed = Other->FormedTick;
	}

	if (Root.FormedTick != OtherFormed)
	{
		return Root.FormedTick < OtherFormed;
	}

	return Root.RootId < OtherId;
}

void FNarrativeCampaign::RebuildRootIndex()
{
	RootsByHolder.Reset();
	TArray<uint64> Ids;
	Roots.GetKeys(Ids);
	Ids.Sort();
	for (uint64 RootId : Ids)
	{
		const FNarrativeRoot& Root = Roots.FindChecked(RootId);
		for (const FNarrativeAccount& Account : Root.Accounts)
		{
			IndexHeldRoot(Account.Holder, RootId);
		}
	}
}
#pragma endregion

#pragma region Dialog
uint64 FNarrativeCampaign::TakeOpportunity(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee)
{
	return DialogPairs.FindOrAdd(MakeTuple(Speaker, Addressee)).Opportunities++;
}

uint64 FNarrativeCampaign::PeekOpportunity(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee) const
{
	const FNarrativeDialogPairState* Pair = DialogPairs.Find(MakeTuple(Speaker, Addressee));
	return Pair ? Pair->Opportunities : 0;
}

int32 FNarrativeCampaign::CountRecentOffers(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, FName Family, int32 Window) const
{
	const FNarrativeDialogPairState* Pair = DialogPairs.Find(MakeTuple(Speaker, Addressee));
	if (!Pair || Window <= 0)
	{
		return 0;
	}
	int32 Count = 0;
	for (int32 Index = FMath::Max(0, Pair->RecentOffers.Num() - Window); Index < Pair->RecentOffers.Num(); ++Index)
	{
		Count += Pair->RecentOffers[Index].Contains(Family) ? 1 : 0;
	}
	return Count;
}

void FNarrativeCampaign::MarkCardSpent(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, FName Card)
{
	// A card is said by someone, to someone: without both there is no pair to remember it in.
	if (!Speaker.IsValid() || !Addressee.IsValid())
	{
		return;
	}

	if (Card.IsNone())
	{
		return;
	}

	const TTuple<FNarrativeEntityId, FNarrativeEntityId> PairKey = MakeTuple(Speaker, Addressee);
	FNarrativeDialogPairState& Pair = DialogPairs.FindOrAdd(PairKey);
	Pair.SpentCards.AddUnique(Card);
}

bool FNarrativeCampaign::IsCardSpent(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, FName Card) const
{
	const TTuple<FNarrativeEntityId, FNarrativeEntityId> PairKey = MakeTuple(Speaker, Addressee);
	const FNarrativeDialogPairState* Pair = DialogPairs.Find(PairKey);
	if (!Pair)
	{
		return false;
	}

	return Pair->SpentCards.Contains(Card);
}

void FNarrativeCampaign::RecordOffer(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, const TArray<FName>& Families)
{
	FNarrativeDialogPairState& Pair = DialogPairs.FindOrAdd(MakeTuple(Speaker, Addressee));
	Pair.RecentOffers.Add(Families);
	if (Pair.RecentOffers.Num() > FNarrativeDialogPairState::MaxRemembered)
	{
		Pair.RecentOffers.RemoveAt(0, Pair.RecentOffers.Num() - FNarrativeDialogPairState::MaxRemembered);
	}
}

TOptional<double> FNarrativeCampaign::ReadAffinityGain(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, int32 Lines) const
{
	const FNarrativeDialogPairState* Pair = DialogPairs.Find(MakeTuple(Observer, Subject));
	const FNarrativeRelation* Relation = FindRelation(Observer, Subject);
	if (!Pair || !Relation || Lines < 1 || Lines > Pair->LineAffinities.Num())
	{
		return TOptional<double>();
	}
	return Relation->Affinity - Pair->LineAffinities[Pair->LineAffinities.Num() - Lines];
}

void FNarrativeCampaign::RecordLineAffinity(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject)
{
	// Only a decided relation has an affinity to measure from: an undecided one reads 0, which no line put there.
	const FNarrativeRelation* Relation = FindRelation(Observer, Subject);
	if (!Relation || !Relation->bDecided)
	{
		return;
	}
	TArray<double>& History = DialogPairs.FindOrAdd(MakeTuple(Observer, Subject)).LineAffinities;
	History.Add(Relation->Affinity);
	if (History.Num() > FNarrativeDialogPairState::MaxLineAffinities)
	{
		History.RemoveAt(0, History.Num() - FNarrativeDialogPairState::MaxLineAffinities);
	}
}

uint64 FNarrativeCampaign::FindAccusation(const FNarrativeEntityId& Accuser, const FNarrativeEntityId& Accused, int32 WithinLines) const
{
	if (!Accuser.IsValid() || !Accused.IsValid())
	{
		return 0;
	}

	const TTuple<FNarrativeEntityId, FNarrativeEntityId> PairKey = MakeTuple(Accuser, Accused);
	const FNarrativeDialogPairState* Pair = DialogPairs.Find(PairKey);
	if (!Pair)
	{
		return 0;
	}

	const bool bSaidLately = Pair->LinesSinceLast > 0 && Pair->LinesSinceLast <= WithinLines;
	const bool bBlamedThem = Pair->LastNamedDoer == Accused;
	if (!bSaidLately || !bBlamedThem)
	{
		return 0;
	}

	// The window counts lines, not time: the deed may have been forgotten since, and then there is nothing to answer.
	const bool bRemembered = Roots.Contains(Pair->LastAboutRoot);
	return bRemembered ? Pair->LastAboutRoot : 0;
}

void FNarrativeCampaign::RecordSaidLine(const FNarrativeEvent& Line)
{
	const TTuple<FNarrativeEntityId, FNarrativeEntityId> SaidKey = MakeTuple(Line.Instigator, Line.Target);
	FNarrativeDialogPairState& Said = DialogPairs.FindOrAdd(SaidKey);
	Said.LastAboutRoot = Line.AboutRoot;
	Said.LastNamedDoer = Line.NamedDoer;
	Said.LinesSinceLast = 1;

	const TTuple<FNarrativeEntityId, FNarrativeEntityId> HeardKey = MakeTuple(Line.Target, Line.Instigator);
	FNarrativeDialogPairState* Heard = DialogPairs.Find(HeardKey);
	const bool bTheySpokeBefore = Heard && Heard->LinesSinceLast > 0;
	if (bTheySpokeBefore)
	{
		++Heard->LinesSinceLast;
	}
}

bool FNarrativeCampaign::AdvanceBeat(double Seconds, FString* OutHeldBy, const FNarrativeBeatContext* Beat)
{
	// A beat never seals past a hold (TDD Pattern 27): a producer that still owes a tick stops it, and says so.
	for (int32 Index = 0; Index < FNarrativeClock::NumProducers; ++Index)
	{
		const ENarrativeProducer Producer = static_cast<ENarrativeProducer>(Index);
		if (Clock.IsHeld(Producer))
		{
			if (OutHeldBy)
			{
				*OutHeldBy = LexToString(Producer);
			}
			++Stats.HeldBeats;
			return false;
		}
	}

	const int64 Before = Clock.GetHorizon();
	Clock.Advance(FMath::Max(0.0, Seconds));
	// Conversation advances thought while the physical threat timer is paused.
	// Carry the exact clock increment, including fractional ticks and infinite pins.
	const int64 Elapsed = Clock.GetHorizon() - Before;
	for (auto& Observer : Minds)
	{
		for (auto& Entry : Observer.Value.Pins)
		{
			int64& Deadline = Entry.Value.ThreatUntilTick;
			if (Deadline >= Before)
			{
				Deadline += FMath::Min(Elapsed, MAX_int64 - Deadline);
			}
		}
	}
	{
		// The decisions this beat seals know which beat it is: a betrayal's grace counts only the party's own lines.
		TGuardValue<const FNarrativeBeatContext*> BeatScope(CurrentBeat, Beat);
		Pump();
	}
	++Stats.Beats;
	return true;
}
#pragma endregion

#pragma region Entities
FNarrativeEntityId FNarrativeCampaign::AllocateRuntimeId()
{
	// Reset and importing older saves can register surviving views ahead of the saved counter.
	FNarrativeEntityId Id;
	do
	{
		Id = FNarrativeEntityId::FromCounter(Header.IdNamespace, Header.NextRuntimeId++);
	}
	while (Entities.Contains(Id));
	return Id;
}

FNarrativeEntityRecord* FNarrativeCampaign::RegisterEntity(const FNarrativeEntityId& Id, const UNarrativeEntityDef& Def)
{
	if (FNarrativeEntityRecord* Existing = Entities.Find(Id))
	{
		return Existing;
	}

	FNarrativeEntityRecord Record;
	Record.Id = Id;
	Record.TemplateId = FSoftObjectPath(&Def);
	Record.DisplayName = Def.GetName();
	Record.Position = Def.StartingCoordinates;
	Record.Mask = Def.Mask;
	Record.Mass = static_cast<float>(Def.Mass);
	Record.bIndividual = Def.bIndividual;
	if (const UArchetypeDef* Archetype = Def.ArchetypeAsset.Get())
	{
		Record.Archetype = FSoftObjectPath(Archetype);
		Record.ArchetypeLocation = Archetype->Location;
	}
	return RegisterEntity(Record, &Def.Mind);
}

FNarrativeEntityRecord* FNarrativeCampaign::RegisterEntity(const FNarrativeEntityRecord& Record, const FNarrativeMindSheet* Sheet)
{
	if (!ensure(Record.Id.IsValid()))
	{
		return nullptr;
	}
	if (FNarrativeEntityRecord* Existing = Entities.Find(Record.Id))
	{
		return Existing;
	}

	FNarrativeEntityRecord& Added = Entities.Add(Record.Id, Record);
	Added.Mask = WithoutNullAxes(Added.Mask);
	if (Sheet && Sheet->bHasMind)
	{
		AddMind(Record.Id, *Sheet);
	}
	UE_LOG(LogNarrativeTrace, Verbose, TEXT("Entity %s (%s) registered%s."), *Record.Id.ToShortString(), *Record.DisplayName,
		Minds.Contains(Record.Id) ? TEXT(" with a mind") : TEXT(""));
	return &Added;
}

FNarrativeMind& FNarrativeCampaign::AddMind(const FNarrativeEntityId& Observer, const FNarrativeMindSheet& Sheet)
{
	FNarrativeMind& Mind = Minds.Add(Observer);
	Mind.Observer = Observer;
	Mind.Sheet = Sheet;
	Mind.IntervalTicks = ToIntervalTicks(Sheet.DecisionInterval);
	Mind.PhaseTicks = static_cast<int64>(NarrativeRng::KeyOf(Observer) % static_cast<uint64>(Mind.IntervalTicks));
	ScheduleFirstDecision(Mind);
	return Mind;
}

void FNarrativeCampaign::ScheduleFirstDecision(FNarrativeMind& Mind) const
{
	// The first instant on this mind's phase that hasn't committed yet.
	const int64 Earliest = Clock.GetFrontier() + 1;
	const int64 Interval = FMath::Max<int64>(1, Mind.IntervalTicks);
	const int64 Offset = ((Earliest - Mind.PhaseTicks) % Interval + Interval) % Interval;
	Mind.NextDecisionTick = Offset == 0 ? Earliest : Earliest + (Interval - Offset);
}

void FNarrativeCampaign::RefreshFromTemplate(const UNarrativeEntityDef& Def)
{
	const FSoftObjectPath TemplateId(&Def);
	for (TPair<FNarrativeEntityId, FNarrativeEntityRecord>& Pair : Entities)
	{
		FNarrativeEntityRecord& Record = Pair.Value;
		if (Record.TemplateId != TemplateId)
		{
			continue;
		}

		Record.Position = Def.StartingCoordinates;
		Record.Mask = WithoutNullAxes(Def.Mask);
		Record.Mass = static_cast<float>(Def.Mass);
		Record.bIndividual = Def.bIndividual;
		Record.Archetype = Def.ArchetypeAsset ? FSoftObjectPath(Def.ArchetypeAsset.Get()) : FSoftObjectPath();
		Record.ArchetypeLocation = Def.ArchetypeAsset ? Def.ArchetypeAsset->Location : FVectorND();

		if (FNarrativeMind* Mind = Minds.Find(Pair.Key))
		{
			Mind->Sheet = Def.Mind;
			Mind->ArchetypeBeliefs.Reset();
			const int64 Interval = ToIntervalTicks(Def.Mind.DecisionInterval);
			if (Interval != Mind->IntervalTicks)
			{
				Mind->IntervalTicks = Interval;
				Mind->PhaseTicks = static_cast<int64>(NarrativeRng::KeyOf(Pair.Key) % static_cast<uint64>(Interval));
				ScheduleFirstDecision(*Mind);
			}
		}
		else if (Def.Mind.bHasMind)
		{
			AddMind(Pair.Key, Def.Mind);
		}
	}
}

void FNarrativeCampaign::SetFactions(const FNarrativeEntityId& Id, const TArray<FName>& Factions)
{
	if (FNarrativeEntityRecord* Record = Entities.Find(Id))
	{
		Record->Factions = Factions;
	}
}

void FNarrativeCampaign::SetFactionBias(FName ObserverFaction, FName SubjectFaction, double Bias)
{
	FactionBiases.Add(TPair<FName, FName>(ObserverFaction, SubjectFaction), FMath::Clamp(Bias, -1.0, 1.0));
}
#pragma endregion

#pragma region Ingress
uint64 FNarrativeCampaign::FindCompletion(uint64 CompletionKey) const
{
	const uint64* EventId = CompletionKey != 0 ? Completions.Find(CompletionKey) : nullptr;
	return EventId ? *EventId : 0;
}

uint64 FNarrativeCampaign::SubmitFact(FNarrativeEvent Fact, ENarrativeProducer Producer)
{
	if (!FNarrativeClock::IsValidProducer(Producer))
	{
		++Stats.InvalidFacts;
		UE_LOG(LogNarrativeTrace, Warning, TEXT("Fact (%s) names producer %d, which isn't one; refused."), *Fact.Label, static_cast<int32>(Producer));
		return 0;
	}

	// A retry that kept its assigned id is the event it already is. Only the store mints ids, so one it
	// never assigned is a forgery or corruption, refused.
	if (Fact.EventId != 0)
	{
		bool bKnown = CommittedEventIds.Contains(Fact.EventId);
		for (const TPair<int64, TArray<FNarrativeEvent>>& Pair : Ingress)
		{
			bKnown = bKnown || Pair.Value.ContainsByPredicate([&Fact](const FNarrativeEvent& Pending) { return Pending.EventId == Fact.EventId; });
		}
		if (!bKnown)
		{
			++Stats.InvalidFacts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("Fact (%s) carries event id %llu the store never assigned; refused."), *Fact.Label, Fact.EventId);
			return 0;
		}
		++Stats.DuplicateCompletions;
		UE_LOG(LogNarrativeTrace, Verbose, TEXT("Resubmitted event %llu (%s) absorbed."), Fact.EventId, *Fact.Label);
		return Fact.EventId;
	}

	// Once-only events (TDD Pattern 11): the same completion reported twice is one event.
	Fact.Producer = static_cast<uint8>(Producer);
	// A key its producer names holds for good: a victim dies once. One derived from an activation only has to outlast a retry.
	const bool bNamedKey = Fact.CompletionKey != 0;
	// A warning replayed after a load (Pattern 21) is a new completion of the same tell: salted with the load's checkpoint,
	// so the saved ledger doesn't absorb it, while a repeat within this session still is.
	if (Fact.Kind == ENarrativeEventKind::WarningSeen && Fact.CompletionKey == 0)
	{
		const FNarrativeMind* Mind = Minds.Find(Fact.Instigator);
		const FNarrativeRelation* Relation = Mind ? Mind->Relations.Find(Fact.Subject) : nullptr;
		if (Relation && Relation->Tell.bWarningReplayDue)
		{
			Fact.CompletionKey = NarrativeRng::Mix(Fact.DeriveCompletionKey() ^ Header.CheckpointId);
		}
	}
	const uint64 CompletionKey = Fact.DeriveCompletionKey();
	if (const uint64 Existing = FindCompletion(CompletionKey))
	{
		++Stats.DuplicateCompletions;
		UE_LOG(LogNarrativeTrace, Verbose, TEXT("Repeated completion %llu from %s (%s) absorbed as event %llu."), CompletionKey, LexToString(Producer), *Fact.Label, Existing);
		return Existing;
	}
	Fact.CompletionKey = CompletionKey;

	if (Fact.OccurrenceTick < 0)
	{
		Fact.OccurrenceTick = Clock.GetHorizon();
	}

	if (Fact.OccurrenceTick <= Clock.GetFrontier())
	{
		// The producer vouched for this tick and then owed it anyway. Recover, but never by design.
		++Stats.LateFacts;
		UE_LOG(LogNarrativeTrace, Warning, TEXT("Late fact from %s for sealed tick %lld (frontier %lld): %s. Moved to the next open tick."), LexToString(Producer), Fact.OccurrenceTick, Clock.GetFrontier(), *Fact.Label);
		Fact.OccurrenceTick = Clock.GetFrontier() + 1;
	}

	// Where it happened: where whoever did it is.
	if (Fact.Place.IsNone())
	{
		const FNarrativeEntityRecord* Instigator = Entities.Find(Fact.Instigator);
		Fact.Place = Instigator ? Instigator->Place : NAME_None;
	}

	Fact.ProducerSequence = Clock.NextSequence(Producer);
	Fact.EventId = FNarrativeEvent::MakeEventId(Fact.Producer, Fact.ProducerSequence);
	if (Fact.RootId == 0)
	{
		Fact.RootId = Fact.EventId;
	}
	if (Fact.ValuationUnitId == 0)
	{
		Fact.ValuationUnitId = Fact.EventId;
	}

	const uint64 EventId = Fact.EventId;
	if (CompletionKey != 0)
	{
		Completions.Add(CompletionKey, EventId);
		if (!bNamedKey)
		{
			CompletionOrder.Add(CompletionKey);
			// Half at a time: the shift is paid for by the facts that filled it.
			if (CompletionOrder.Num() >= 2 * RecentCompletions)
			{
				for (int32 Index = 0; Index < RecentCompletions; ++Index)
				{
					Completions.Remove(CompletionOrder[Index]);
				}
				CompletionOrder.RemoveAt(0, RecentCompletions);
			}
		}
	}
	Ingress.FindOrAdd(Fact.OccurrenceTick).Add(MoveTemp(Fact));
	return EventId;
}

int32 FNarrativeCampaign::GetPendingFactCount() const
{
	int32 Count = 0;
	for (const TPair<int64, TArray<FNarrativeEvent>>& Pair : Ingress)
	{
		Count += Pair.Value.Num();
	}
	return Count;
}

int32 FNarrativeCampaign::Pump(int32 DecisionBudget)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FNarrativeCampaign::Pump)

	if (!ensureMsgf(!bPumping, TEXT("FNarrativeCampaign::Pump re-entered from a listener.")))
	{
		return 0;
	}
	TGuardValue<bool> Guard(bPumping, true);

	int32 Decisions = 0;
	const int64 Sealed = Clock.GetSealedThrough();
	// Idle minds and facts can consume work without producing any relationship decisions.
	// Yield only between complete ticks so a causal layer is never split.
	int32 TicksLeft = DecisionBudget;
	while (Clock.GetFrontier() < Sealed && Decisions < DecisionBudget && TicksLeft > 0)
	{
		// Jump straight to the next tick with work: an ingress fact, scheduled work or a scheduled decision.
		int64 NextWork = ScheduledWork.IsEmpty() ? TNumericLimits<int64>::Max() : ScheduledWork.HeapTop().DueTick;
		for (const TPair<int64, TArray<FNarrativeEvent>>& Pair : Ingress)
		{
			NextWork = FMath::Min(NextWork, Pair.Key);
		}
		for (const TPair<FNarrativeEntityId, FNarrativeMind>& Pair : Minds)
		{
			NextWork = FMath::Min(NextWork, Pair.Value.NextDecisionTick);
		}

		if (NextWork > Sealed)
		{
			Clock.CommitThrough(Sealed);
			break;
		}

		--TicksLeft;
		CommitTick(NextWork, Decisions);
		Clock.CommitThrough(NextWork);
	}

	// Ticks without work are skipped, not committed one by one: prune against the frontier they reached.
	PruneDuels(Clock.GetFrontier());
	FlushNotifications();
	return Decisions;
}

void FNarrativeCampaign::CommitTick(int64 Tick, int32& InOutDecisions)
{
	if (TArray<FNarrativeEvent> Facts; Ingress.RemoveAndCopyValue(Tick, Facts))
	{
		Facts.StableSort(&PrecedesInTick);

		// One batch per causal layer: deltas within it sum, then cap; later layers cap separately.
		int32 Begin = 0;
		while (Begin < Facts.Num())
		{
			int32 End = Begin + 1;
			while (End < Facts.Num() && Facts[End].CausalLayer == Facts[Begin].CausalLayer)
			{
				++End;
			}
			CommitLayer(Tick, MakeArrayView(Facts.GetData() + Begin, End - Begin));
			Begin = End;
		}
	}

	RunScheduledWork(Tick);
	RunDecisions(Tick, InOutDecisions);
}

void FNarrativeCampaign::CommitLayer(int64 Tick, TArrayView<FNarrativeEvent> Facts)
{
	struct FPairBatch
	{
		FNarrativeEntityId Observer;
		FNarrativeEntityId Instigator;
		double Sum = 0.0;
		TArray<FNarrativeValuationRecord> Records;
	};
	TArray<FPairBatch> Batches;
	TArray<FBeliefBatch> BeliefBatches;

	// Every relation this batch reads or writes stays put until the batch is applied: a capacity
	// eviction mid-gather would drop a deed already counted (TDD Pattern 16).
	Reserved.Reset();
	auto Reserve = [this](const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject)
	{
		Reserved.Add(TPair<FNarrativeEntityId, FNarrativeEntityId>(Observer, Subject));
	};

	for (FNarrativeEvent& Fact : Facts)
	{
		// (1) Validate and commit world consequences once.
		if (CommittedEventIds.Contains(Fact.EventId))
		{
			++Stats.DuplicateEvents;
			continue;
		}
		if (!Fact.Instigator.IsValid() || !Entities.Contains(Fact.Instigator))
		{
			++Stats.InvalidFacts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("Fact %llu (%s) names no known instigator; dropped."), Fact.EventId, *Fact.Label);
			continue;
		}
		if (Fact.Target.IsValid() && !Entities.Contains(Fact.Target))
		{
			++Stats.InvalidFacts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("Fact %llu (%s) names an unknown target %s; dropped."), Fact.EventId, *Fact.Label, *Fact.Target.ToShortString());
			continue;
		}
		if (Fact.EnvelopeVersion != FNarrativeEvent::SchemaVersion)
		{
			++Stats.InvalidFacts;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("Fact %llu (%s) has envelope version %d, expected %d; dropped."),
				Fact.EventId, *Fact.Label, Fact.EnvelopeVersion, FNarrativeEvent::SchemaVersion);
			continue;
		}
		CommittedEventIds.Add(Fact.EventId);
		++Stats.CommittedEvents;
		// What the word is worth to its listener, for the deed it tells of. The act of telling is worth itself.
		double WordWeight = 1.0;
		const bool bClaim = Fact.Kind == ENarrativeEventKind::Claim;
		if (bClaim)
		{
			// Its line committed in an earlier layer. What the claim is, if a deed at all, depends on what its listener knows.
			ReconcileClaim(Tick, Fact, WordWeight);
		}

		FNarrativeEvent Retold;
		const bool bReport = Fact.Kind == ENarrativeEventKind::Report;
		if (bReport)
		{
			ReconcileReport(Tick, Fact, WordWeight);
		}

		ApplyWorldConsequences(Tick, Fact);
		CommittedNotices.Add(Fact);
		// What choosing this says about who chose it, deed or not.
		GatherEvidence(Tick, Fact, BeliefBatches);

		// Word of a deed is worth what the deed is, to one who took it, by the report's weight (Pattern 23): valued through the
		// deed's own unit, so whoever saw it or heard it before isn't moved again (MD7). A claim taken in conversation is the
		// same word, and the only one that arrives in a preset where word doesn't travel. An admission is two things: the act
		// of owning up, and the deed its listener now knows the speaker did.
		const bool bRetold = (bReport || bClaim) && MakeRetoldDeed(Fact, Retold);
		struct FValued
		{
			const FNarrativeEvent* Deed;
			double Weight;
		};
		TArray<FValued, TInlineAllocator<2>> Valued;
		if (Fact.IsDeed())
		{
			Valued.Add({&Fact, 1.0});
		}
		if (bRetold && Retold.IsDeed())
		{
			Valued.Add({&Retold, WordWeight});
		}

		for (const FValued& Entry : Valued)
		{
			const FNarrativeEvent& Deed = *Entry.Deed;
			const double Weight = Entry.Weight;

			// A blow struck inside a duel between the two is sanctioned: it moves regard only at the duel scale, for everyone.
			// The producer's ruling, made as it was struck, stands; without one, the duel's window at its occurrence decides.
			const bool bBlow = (Deed.Kind == ENarrativeEventKind::Attack || Deed.Kind == ENarrativeEventKind::AttackAttempt) && Deed.Target.IsValid();
			const bool bSanctioned = bBlow && (Deed.Sanction == ENarrativeSanction::Unruled
				? IsSanctioned(Deed.Instigator, Deed.Target, Deed.OccurrenceTick)
				: Deed.Sanction == ENarrativeSanction::Sanctioned);

			// (2) Gather each recipient's observation, freezing care at the committed affinities.
			TArray<FNarrativeEntityId, TInlineAllocator<8>> Witnesses;
			if (Deed.Recipients.IsEmpty())
			{
				Witnesses.Add(Deed.Instigator);
				if (Deed.Target.IsValid())
				{
					Witnesses.AddUnique(Deed.Target);
				}
			}
			else
			{
				for (const FNarrativeRecipient& Recipient : Deed.Recipients)
				{
					if (!Entities.Contains(Recipient.Id))
					{
						++Stats.UnknownRecipients;
						UE_LOG(LogNarrativeTrace, Verbose, TEXT("Fact %llu (%s): recipient %s is unknown; skipped."), Deed.EventId, *Deed.Label, *Recipient.Id.ToShortString());
						continue;
					}
					// Seeing the result creates an account, but cannot spend the valuation
					// unit against an unknown actor. A claim or report they believe supplies it (MakeRetoldDeed).
					if (Recipient.bPerceivedDoer)
					{
						Witnesses.AddUnique(Recipient.Id);
					}
				}
			}
			Witnesses.Sort();

			for (const FNarrativeEntityId& Witness : Witnesses)
			{
				FNarrativeMind* Mind = Minds.Find(Witness);
				const FNarrativeEntityRecord* WitnessRecord = Entities.Find(Witness);
				// A mind keeps no ledger of its own deeds, and the dead keep none at all.
				if (!Mind || Witness == Deed.Instigator || !WitnessRecord || WitnessRecord->LifeState == ENarrativeLifeState::Dead)
				{
					continue;
				}

				// Valued already, or gathered already in this batch: once per observer per unit.
				const bool bInBatch = Batches.ContainsByPredicate([&](const FPairBatch& Candidate)
				{
					return Candidate.Observer == Witness && Candidate.Records.ContainsByPredicate([&](const FNarrativeValuationRecord& Record)
					{
						return Record.ValuationUnitId == Deed.ValuationUnitId;
					});
				});
				if (bInBatch || Mind->ValuedUnits.Contains(Deed.ValuationUnitId))
				{
					++Stats.DuplicateValuations;
					continue;
				}

				// The deed's own relation first: the one that must exist for anything to be valued.
				FNarrativeRelation* InstigatorRelation = EnsureRelation(*Mind, Deed.Instigator, Tick);
				if (!InstigatorRelation)
				{
					// Refused for capacity, or not an individual: the unit stays unvalued for this mind, so nothing is consumed silently.
					continue;
				}
				Reserve(Witness, Deed.Instigator);

				double Care = 0.0;
				if (Deed.Target == Witness)
				{
					Care = 1.0;
				}
				else if (Deed.Target.IsValid())
				{
					// Care reads the witness's committed affinity of the target, or its first impression if
					// the target is new; never the truth. An optional relation: without room, care is 0.
					if (const FNarrativeRelation* TargetRelation = EnsureRelation(*Mind, Deed.Target, Tick, /*bRequired*/ false))
					{
						Reserve(Witness, Deed.Target);
						Care = FMath::Clamp(TargetRelation->Affinity, -1.0, 1.0);
					}
				}

				const double Approval = ApprovalOf(*Mind, Deed);
				const double TargetMass = Deed.Target.IsValid() ? FMath::Max(1.0, static_cast<double>(Deed.TargetMass)) : 1.0;
				const double Delta = NarrativeMath::RegardDelta(Deed.Strength, Deed.Stance, Care, Approval, TargetMass, Weight) * (bSanctioned ? DuelHarmScale : 1.0);

				FPairBatch* Batch = Batches.FindByPredicate([&](const FPairBatch& Candidate)
				{
					return Candidate.Observer == Witness && Candidate.Instigator == Deed.Instigator;
				});
				if (!Batch)
				{
					Batch = &Batches.AddDefaulted_GetRef();
					Batch->Observer = Witness;
					Batch->Instigator = Deed.Instigator;
				}
				Batch->Sum += Delta;

				FNarrativeValuationRecord& Record = Batch->Records.AddDefaulted_GetRef();
				Record.EventId = Deed.EventId;
				Record.ValuationUnitId = Deed.ValuationUnitId;
				Record.Tick = Tick;
				Record.Instigator = Deed.Instigator;
				Record.Target = Deed.Target;
				Record.Label = bSanctioned ? Deed.Label + TEXT(" (in a duel)") : Deed.Label;
				Record.Care = Care;
				Record.Approval = Approval;
				Record.TargetMass = TargetMass;
				Record.RegardDelta = Delta;
			}
		}
	}

	// (3) Beliefs first, each from the prior it held before this layer; they and regard never read each other here.
	for (const FBeliefBatch& Batch : BeliefBatches)
	{
		ApplyEvidence(Tick, Batch);
	}

	// (4) Apply each pair's summed deltas once, then cap: decay to the deed's tick, then add. A unit
	// counts as valued only here, once its effect is committed.
	for (FPairBatch& Batch : Batches)
	{
		FNarrativeMind& Mind = Minds.FindChecked(Batch.Observer);
		FNarrativeRelation* Relation = Mind.Relations.Find(Batch.Instigator);
		if (!ensureMsgf(Relation, TEXT("A reserved relation %s -> %s vanished mid-batch."), *Batch.Observer.ToShortString(), *Batch.Instigator.ToShortString()))
		{
			continue;
		}

		const double Before = NarrativeMath::DecayRegard(Relation->Regard, NarrativeTime::ToSeconds(Tick - Relation->RegardTick), Mind.Sheet.RegardMemory);
		const double After = NarrativeMath::ClipRegard(Before + Batch.Sum, Mind.Sheet.Loyalty);
		Relation->Regard = After;
		Relation->RegardTick = Tick;
		Relation->LastTouchedTick = Tick;

		for (FNarrativeValuationRecord& Record : Batch.Records)
		{
			Mind.ValuedUnits.Add(Record.ValuationUnitId);
			Mind.ValuedOrder.Add(Record.ValuationUnitId);
			++Stats.Valuations;
			Record.RegardBefore = Before;
			Record.RegardAfter = After;
			UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s values %s's '%s' (event %llu, unit %llu): care %.3f approval %.3f mass %.2f dR %+.3f; R %.3f -> %.3f"),
				Tick, *Batch.Observer.ToShortString(), *Batch.Instigator.ToShortString(), *Record.Label, Record.EventId, Record.ValuationUnitId,
				Record.Care, Record.Approval, Record.TargetMass, Record.RegardDelta, Before, After);
			Mind.RecentValuations.Add(Record);
		}
		if (Mind.RecentValuations.Num() > FNarrativeMind::MaxValuationRecords)
		{
			Mind.RecentValuations.RemoveAt(0, Mind.RecentValuations.Num() - FNarrativeMind::MaxValuationRecords);
		}
		ForgetSpentUnits(Mind);
	}
	Reserved.Reset();
}

void FNarrativeCampaign::ForgetSpentUnits(FNarrativeMind& Mind) const
{
	// Once per RecentUnits added, so the sweep is paid for however many the campaign still needs.
	constexpr int32 Recent = FNarrativeMind::RecentUnits;
	const int32 Num = Mind.ValuedOrder.Num();
	if (Num <= Recent || Num / Recent == Mind.ValuedSweeps)
	{
		return;
	}

	// A unit comes back only by word of a remembered deed, or as another ending of a surrender.
	TSet<uint64> Returning;
	for (const TPair<uint64, FNarrativeRoot>& Pair : Roots)
	{
		Returning.Add(Pair.Value.Payload.ValuationUnitId);
	}
	for (const TPair<FNarrativeEntityId, FNarrativeSubmission>& Pair : Submissions)
	{
		Returning.Add(Pair.Value.GetValuationUnitId());
	}
	for (const FNarrativeSubmission& Mercy : Mercies)
	{
		Returning.Add(Mercy.GetValuationUnitId());
	}

	TArray<uint64> Kept;
	Kept.Reserve(Num);
	for (int32 Index = 0; Index < Num; ++Index)
	{
		const uint64 Unit = Mind.ValuedOrder[Index];
		if (Index >= Num - Recent || Returning.Contains(Unit))
		{
			Kept.Add(Unit);
		}
		else
		{
			Mind.ValuedUnits.Remove(Unit);
		}
	}
	Mind.ValuedOrder = MoveTemp(Kept);
	Mind.ValuedSweeps = Mind.ValuedOrder.Num() / Recent;
}

void FNarrativeCampaign::ApplyWorldConsequences(int64 Tick, const FNarrativeEvent& Fact)
{
	RecentEvents.Add(Fact);
	if (RecentEvents.Num() > MaxRecentEvents)
	{
		RecentEvents.RemoveAt(0, RecentEvents.Num() - MaxRecentEvents);
	}

	switch (Fact.Kind)
	{
	case ENarrativeEventKind::Line:
		// Before the line is valued or decided on: each side's affinity as the line found it (Affinity Gained reads these).
		if (Fact.Target.IsValid() && Fact.Target != Fact.Instigator)
		{
			RecordLineAffinity(Fact.Instigator, Fact.Target);
			RecordLineAffinity(Fact.Target, Fact.Instigator);
			RecordSaidLine(Fact);
		}
		break;

	case ENarrativeEventKind::Encounter:
		{
			// A meeting: each side with a mind forms its first impression of the other. Optional, unless pinned.
			if (FNarrativeMind* Mind = Minds.Find(Fact.Instigator); Mind && Fact.Target.IsValid())
			{
				EnsureRelation(*Mind, Fact.Target, Tick, Mind->IsPinned(Fact.Target, Tick));
			}
			if (FNarrativeMind* Mind = Minds.Find(Fact.Target); Mind && Fact.Instigator.IsValid())
			{
				EnsureRelation(*Mind, Fact.Instigator, Tick, Mind->IsPinned(Fact.Instigator, Tick));
			}
		}
		break;

	case ENarrativeEventKind::Death:
		// Whoever answers for it, if anyone: the victim died either way.
		if (FNarrativeEntityRecord* Victim = Entities.Find(Fact.Target.IsValid() ? Fact.Target : Fact.Instigator))
		{
			Victim->LifeState = ENarrativeLifeState::Dead;
			// The dead keep their place in the party (its portrait shows the death); they never betray or leave it on their
			// own. A duel the victim fought is over.
			EndDuel(Victim->Id, ENarrativeDuelEnd::Died);
			EndSubmission(Victim->Id, ENarrativeSubmissionEnd::Finished);
			Mercies.RemoveAll([Victim](const FNarrativeSubmission& Mercy) { return Mercy.Loser == Victim->Id; });
		}
		break;

	case ENarrativeEventKind::WarningSeen:
		if (FNarrativeMind* Mind = Minds.Find(Fact.Instigator))
		{
			FNarrativeRelation* Relation = Mind->Relations.Find(Fact.Subject);
			// A warning owed again after a load: playing it releases harm once more, and changes nothing the save held.
			if (Relation && Relation->Tell.bActive && Relation->Tell.bWarningReplayDue && Fact.ActivationId == Relation->Tell.GetIdentity())
			{
				Relation->Tell.bWarningReplayDue = false;
				TellNotices.Add({FTellNotice::EKind::Seen, Fact.Instigator, Fact.Subject});
				UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s's warning to %s was seen again after the load."), Tick, *Fact.Instigator.ToShortString(), *Fact.Subject.ToShortString());
			}
			// Only the warning for this very turn, finished after it, opens the barrier.
			else if (Relation && Relation->Tell.bActive && !Relation->Tell.bWarningSeen && Fact.OccurrenceTick >= Relation->Tell.StartTick
				&& Fact.ActivationId == Relation->Tell.GetIdentity())
			{
				Relation->Tell.bWarningSeen = true;
				Relation->Tell.WarningSeenTick = Tick;
				// The world warning also starts a betrayal's grace, unless the drawer already showed it.
				if (!Relation->Tell.bGraceStarted)
				{
					Relation->Tell.bGraceStarted = true;
					Relation->Tell.GraceStartTick = Tick;
				}
				TellNotices.Add({FTellNotice::EKind::Seen, Fact.Instigator, Fact.Subject});
				UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s's warning to %s was seen."), Tick, *Fact.Instigator.ToShortString(), *Fact.Subject.ToShortString());
			}
		}
		break;

	default:
		break;
	}

	// After the consequences: a death's victim is dead by now, and keeps no account of it.
	if (FormsRoot(Fact))
	{
		FormRoot(Tick, Fact);
	}
}

void FNarrativeCampaign::RunDecisions(int64 Tick, int32& InOutDecisions)
{
	// Few decide at any one tick: order those alone, not every mind.
	TArray<FNarrativeEntityId, TInlineAllocator<8>> Due;
	for (const TPair<FNarrativeEntityId, FNarrativeMind>& Pair : Minds)
	{
		if (Pair.Value.NextDecisionTick == Tick)
		{
			Due.Add(Pair.Key);
		}
	}

	Due.Sort();
	for (const FNarrativeEntityId& Observer : Due)
	{
		FNarrativeMind& Mind = Minds.FindChecked(Observer);
		const FNarrativeEntityRecord* Self = Entities.Find(Observer);
		if (Self && Self->LifeState == ENarrativeLifeState::Alive)
		{
			// One consistent snapshot: every relation of this mind is decided at this instant.
			for (const FNarrativeEntityId& Subject : SortedKeys(Mind.Relations))
			{
				Decide(Mind, Mind.Relations.FindChecked(Subject), Tick);
				++InOutDecisions;
			}

			// A betrayal whose grace ran out commits after the whole snapshot is decided, once (TDD Pattern 20).
			if (IsPartyMember(Observer))
			{
				for (const FNarrativeEntityId& Subject : SortedKeys(Mind.Relations))
				{
					const FNarrativeRelation& Relation = Mind.Relations.FindChecked(Subject);
					if (Relation.Tell.bActive && Relation.Tell.GraceDecisions >= BetrayalGrace && IsPartyMember(Subject))
					{
						CommitBetrayal(Observer, Subject, Relation.Tell, Tick);
						break;
					}
				}
			}
		}

		Mind.LastCommittedTick = Tick;
		// At least a tick on, or a mind with nothing to decide would hold the commit loop at this tick.
		Mind.NextDecisionTick = Tick + FMath::Max<int64>(1, Mind.IntervalTicks);
	}
}

void FNarrativeCampaign::Decide(FNarrativeMind& Mind, FNarrativeRelation& Relation, int64 Tick)
{
	const FNarrativeMindSheet& Sheet = Mind.Sheet;

	AdvanceNoise(Mind, Relation, Tick);
	if (Learning.bEnabled)
	{
		AgeBelief(Mind, Relation, Tick);
	}

	const double RegardNow = NarrativeMath::DecayRegard(Relation.Regard, NarrativeTime::ToSeconds(Tick - Relation.RegardTick), Sheet.RegardMemory);
	const double Affinity = ComputeAffinity(Mind, Relation, RegardNow, Relation.Parts);

	NarrativeMath::FSchmitt Trigger;
	Trigger.HostileThreshold = Sheet.HostileThreshold;
	Trigger.FriendlyThreshold = Sheet.FriendlyThreshold;
	Trigger.Hysteresis = Sheet.Hysteresis;
	ensureMsgf(Trigger.IsValid(), TEXT("%s's stance bands overlap: HostileThreshold + Hysteresis must stay below FriendlyThreshold - Hysteresis."),
		*Mind.Observer.ToShortString());

	const ENarrativeStance Old = Relation.Stance;
	const ENarrativeStance New = NarrativeStance::FromSign(Trigger.Update(NarrativeStance::ToSign(Old), Affinity));

	const bool bFirst = !Relation.bDecided;
	Relation.Affinity = Affinity;
	Relation.Stance = New;
	Relation.AsOfTick = Tick;
	Relation.bDecided = true;
	++Relation.DecisionCount;
	++Relation.Revision;
	++Stats.Decisions;

	UE_LOG(LogNarrativeTrace, VeryVerbose, TEXT("[%lld] %s -> %s #%lld: pos %.3f tanhR %.3f bias %.3f affinity %.3f %s"),
		Tick, *Mind.Observer.ToShortString(), *Relation.Subject.ToShortString(), Relation.DecisionCount,
		Relation.Parts.Position, Relation.Parts.TanhRegard, Relation.Parts.Bias, Affinity, LexToString(New));

	AdvanceGrace(Mind, Relation, Old, New, Tick);

	if (New == Old)
	{
		// The first decision is news even when it stays None: views show None explicitly, not their default.
		if (bFirst)
		{
			StanceNotices.Add({Mind.Observer, Relation.Subject, Old, New, Tick});
		}
		return;
	}

	++Relation.Flips;
	StanceNotices.Add({Mind.Observer, Relation.Subject, Old, New, Tick});

	if (New == ENarrativeStance::Hostile)
	{
		// A social turn to Hostile raises the tell: harm waits until its warning has been seen.
		Relation.Tell = FNarrativeTell();
		Relation.Tell.bActive = true;
		Relation.Tell.StartTick = Tick;
		Relation.Tell.StartDecision = Relation.DecisionCount;
		for (int32 Index = Mind.RecentValuations.Num() - 1; Index >= 0; --Index)
		{
			if (Mind.RecentValuations[Index].Instigator == Relation.Subject)
			{
				Relation.Tell.CauseEventId = Mind.RecentValuations[Index].EventId;
				break;
			}
		}
		// Turned inside the paused conversation it is in: the drawer shows the warning at once (Pattern 27), so the grace
		// starts now. Harm still waits for the world warning.
		if (CurrentBeat && CurrentBeat->Involves(Mind.Observer))
		{
			Relation.Tell.bGraceStarted = true;
			Relation.Tell.GraceStartTick = Tick;
		}
		TellNotices.Add({FTellNotice::EKind::Started, Mind.Observer, Relation.Subject});
	}
	else if (Old == ENarrativeStance::Hostile && Relation.Tell.bActive)
	{
		const bool bWasPending = !Relation.Tell.IsReleased();
		Relation.Tell = FNarrativeTell();
		if (bWasPending)
		{
			// A reversal before release cancels the pending attack.
			TellNotices.Add({FTellNotice::EKind::Cancelled, Mind.Observer, Relation.Subject});
		}
	}

	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s -> %s: %s -> %s (affinity %.3f)"), Tick, *Mind.Observer.ToShortString(),
		*Relation.Subject.ToShortString(), LexToString(Old), LexToString(New), Affinity);
}

FNarrativeRelation* FNarrativeCampaign::EnsureRelation(FNarrativeMind& Mind, const FNarrativeEntityId& Subject, int64 Tick, bool bRequired)
{
	if (FNarrativeRelation* Existing = Mind.Relations.Find(Subject))
	{
		Existing->LastTouchedTick = Tick;
		return Existing;
	}

	// Minds relate only to individuals: objects and shared kinds stay on the faction tables.
	const FNarrativeEntityRecord* SubjectRecord = Entities.Find(Subject);
	if (!SubjectRecord || Subject == Mind.Observer || !SubjectRecord->bIndividual)
	{
		return nullptr;
	}

	// A pinned subject (party, threat) is never optional.
	bRequired = bRequired || Mind.IsPinned(Subject, Tick);

	const FNarrativeMindSheet& Budget = Mind.Sheet;
	int32 Protected = 0;
	for (const TPair<FNarrativeEntityId, FNarrativeRelation>& Pair : Mind.Relations)
	{
		Protected += Mind.IsProtected(Pair.Value, Tick) ? 1 : 0;
	}

	// An exhausted protected budget is a capacity failure: it blocks new optional relations (Pattern 12).
	if (!bRequired && Protected >= FMath::Max(1, Budget.ProtectedCapacity))
	{
		++Mind.CapacityFailures;
		++Stats.CapacityFailures;
		UE_LOG(LogNarrativeTrace, Warning, TEXT("%s's protected budget is exhausted (%d of %d); refused an optional relation with %s."),
			*Mind.Observer.ToShortString(), Protected, Budget.ProtectedCapacity, *Subject.ToShortString());
		return nullptr;
	}

	if (Mind.Relations.Num() >= FMath::Max(1, Budget.RelationCapacity))
	{
		// Forget what matters least: never a protected relation or one the commit in progress holds; a
		// neutral one before a live grudge or debt; then the least recently touched; then by id.
		FNarrativeEntityId Forget;
		bool bForgetHasRegard = true;
		int64 Oldest = TNumericLimits<int64>::Max();
		for (const FNarrativeEntityId& Key : SortedKeys(Mind.Relations))
		{
			const FNarrativeRelation& Candidate = Mind.Relations.FindChecked(Key);
			if (Mind.IsProtected(Candidate, Tick) || Reserved.Contains(TPair<FNarrativeEntityId, FNarrativeEntityId>(Mind.Observer, Key)))
			{
				continue;
			}

			const double RegardNow = NarrativeMath::DecayRegard(Candidate.Regard, NarrativeTime::ToSeconds(Tick - Candidate.RegardTick), Budget.RegardMemory);
			const bool bHasRegard = FMath::Abs(RegardNow) >= FNarrativeMind::LiveRegard;
			const bool bBetter = !Forget.IsValid() || (!bHasRegard && bForgetHasRegard) || (bHasRegard == bForgetHasRegard && Candidate.LastTouchedTick < Oldest);
			if (bBetter)
			{
				Forget = Key;
				bForgetHasRegard = bHasRegard;
				Oldest = Candidate.LastTouchedTick;
			}
		}
		if (!Forget.IsValid())
		{
			++Mind.CapacityFailures;
			++Stats.CapacityFailures;
			UE_LOG(LogNarrativeTrace, Warning, TEXT("%s's relations are all protected or in use (%d protected); refused a relation with %s."),
				*Mind.Observer.ToShortString(), Protected, *Subject.ToShortString());
			return nullptr;
		}
		UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s forgets %s to make room for %s."), Tick, *Mind.Observer.ToShortString(),
			*Forget.ToShortString(), *Subject.ToShortString());
		Mind.Relations.Remove(Forget);
	}

	const FNarrativeMindSheet& Sheet = Mind.Sheet;
	const FNarrativeEntityRecord* Self = Entities.Find(Mind.Observer);
	const FVectorND SelfX = Self ? Self->Position : FVectorND();
	const FNarrativeMask& Mask = Self ? Self->Mask : FNarrativeMask();
	const FVectorND& Stereotype = GetArchetypeBelief(Mind, *SubjectRecord);

	FNarrativeRelation Relation;
	Relation.Subject = Subject;
	Relation.CreatedTick = Tick;
	Relation.LastTouchedTick = Tick;
	Relation.RegardTick = Tick;
	Relation.NoiseTick = Tick;
	Relation.AsOfTick = Tick;
	Relation.BeliefTick = Tick;

	// First impression (§4.2): the believer's idea of the subject's archetype, leaning toward itself by
	// π. The subject's true position is never read. One stationary draw starts the noise.
	const NarrativeRng::FKey Draw(Header.Seed, Mind.Observer, Subject, ENarrativeRngPurpose::StanceNoise, 0);
	const double Variance = FMath::Square(static_cast<double>(Sheet.PriorSpread));
	TArray<double, TInlineAllocator<16>> SelfOnMask;
	TArray<double, TInlineAllocator<16>> StereotypeOnMask;
	GatherOnMask(Mask, SelfX, SelfOnMask);
	GatherOnMask(Mask, Stereotype, StereotypeOnMask);
	TArray<double, TInlineAllocator<16>> Means;
	Means.SetNumZeroed(Mask.Axes.Num());
	const TConstArrayView<double> StereotypeView(StereotypeOnMask);
	NarrativeMath::FirstImpressionMean(SelfOnMask, &StereotypeView, Sheet.PriorSelfWeight, Means);
	for (int32 Index = 0; Index < Mask.Axes.Num(); ++Index)
	{
		const TSoftObjectPtr<UNarrativeBasisVector>& Axis = Mask.Axes[Index];
		Relation.Mean.SetCoordinate(Axis, static_cast<float>(Means[Index]));
		Relation.Variance.SetCoordinate(Axis, static_cast<float>(Variance));
		Relation.Noise.SetCoordinate(Axis, static_cast<float>(Draw.Normal(NarrativeRng::AxisKey(Axis.ToSoftObjectPath()))));
	}
	Relation.PriorMean = Relation.Mean;
	Relation.NoiseIndex = 0;

	// Until its first decision, the first impression's affinity serves as care.
	Relation.Affinity = ComputeAffinity(Mind, Relation, 0.0, Relation.Parts);

	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s meets %s (%s): first affinity %.3f"), Tick, *Mind.Observer.ToShortString(),
		*Subject.ToShortString(), *SubjectRecord->DisplayName, Relation.Affinity);
	return &Mind.Relations.Add(Subject, MoveTemp(Relation));
}

const FVectorND& FNarrativeCampaign::GetArchetypeBelief(FNarrativeMind& Mind, const FNarrativeEntityRecord& Subject)
{
	static const FVectorND Neutral;
	if (!Subject.Archetype.IsValid())
	{
		// Without an archetype the stereotype is neutral.
		return Neutral;
	}

	if (const FVectorND* Known = Mind.ArchetypeBeliefs.Find(Subject.Archetype))
	{
		return *Known;
	}

	// Each mind's archetype belief starts where the archetype is authored, unless its worldview says otherwise.
	const TSoftObjectPtr<UArchetypeDef> Key{Subject.Archetype};
	const FVectorND* Override = Mind.Sheet.WorldviewOverrides.Find(Key);
	return Mind.ArchetypeBeliefs.Add(Subject.Archetype, Override ? *Override : Subject.ArchetypeLocation);
}

void FNarrativeCampaign::AdvanceNoise(const FNarrativeMind& Mind, FNarrativeRelation& Relation, int64 Tick) const
{
	const FNarrativeEntityRecord* Self = Entities.Find(Mind.Observer);
	if (!Self)
	{
		return;
	}

	const int64 DeltaTicks = Tick - Relation.NoiseTick;
	const FNarrativeMask& Mask = Self->Mask;

	// An axis the mask gained after the relation was made starts at its stationary draw.
	const NarrativeRng::FKey Initial(Header.Seed, Mind.Observer, Relation.Subject, ENarrativeRngPurpose::StanceNoise, 0);
	for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Mask.Axes)
	{
		if (!Relation.Noise.GetBasis().Contains(Axis))
		{
			Relation.Noise.SetCoordinate(Axis, static_cast<float>(Initial.Normal(NarrativeRng::AxisKey(Axis.ToSoftObjectPath()))));
		}
	}

	if (DeltaTicks <= 0)
	{
		return;
	}

	// The exact OU transition, keyed by this relation's step number: the stance's distribution at
	// any instant is independent of when anyone looked (§6.2).
	++Relation.NoiseIndex;
	const NarrativeRng::FKey Step(Header.Seed, Mind.Observer, Relation.Subject, ENarrativeRngPurpose::StanceNoise, static_cast<uint64>(Relation.NoiseIndex));
	TArray<double, TInlineAllocator<16>> Z;
	TArray<double, TInlineAllocator<16>> Xi;
	for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Mask.Axes)
	{
		Z.Add(Relation.Noise.GetCoordinate(Axis));
		Xi.Add(Step.Normal(NarrativeRng::AxisKey(Axis.ToSoftObjectPath())));
	}
	NarrativeMath::OuStep(Z, NarrativeTime::ToSeconds(DeltaTicks), FMath::Max(0.01, static_cast<double>(Mind.Sheet.NoiseMemory)), Xi);
	for (int32 Index = 0; Index < Mask.Axes.Num(); ++Index)
	{
		Relation.Noise.SetCoordinate(Mask.Axes[Index], static_cast<float>(Z[Index]));
	}
	Relation.NoiseTick = Tick;
}

double FNarrativeCampaign::ComputeAffinity(const FNarrativeMind& Mind, const FNarrativeRelation& Relation, double RegardNow, FNarrativeAffinityParts& OutParts) const
{
	const FNarrativeMindSheet& Sheet = Mind.Sheet;
	const FNarrativeEntityRecord* Self = Entities.Find(Mind.Observer);

	// a_pos: am I like the one I believe you to be? On my axes only, through the noise sample (§6.1).
	double Position = 0.0;
	if (Self && !Self->Mask.IsEmpty())
	{
		TArray<double, TInlineAllocator<16>> SelfX;
		TArray<double, TInlineAllocator<16>> Sample;
		GatherOnMask(Self->Mask, Self->Position, SelfX);
		for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Self->Mask.Axes)
		{
			const double Sd = FMath::Sqrt(FMath::Max(0.0, static_cast<double>(Relation.Variance.GetCoordinate(Axis))));
			Sample.Add(Relation.Mean.GetCoordinate(Axis) + Sd * Relation.Noise.GetCoordinate(Axis));
		}
		Position = NarrativeMath::MaskedCosine(SelfX, Sample);
	}

	OutParts.Position = Position;
	OutParts.TanhRegard = FMath::Tanh(RegardNow);
	OutParts.Bias = FMath::Clamp(static_cast<double>(Sheet.Bias) + GetFactionBias(Mind.Observer, Relation.Subject), -1.0, 1.0);
	OutParts.PositionWeight = Sheet.PositionWeight;
	OutParts.RegardWeight = Sheet.RegardWeight;
	return NarrativeMath::CombineAffinity(Position, RegardNow, Sheet.PositionWeight, Sheet.RegardWeight, OutParts.Bias);
}

double FNarrativeCampaign::GetFactionBias(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const
{
	const FNarrativeEntityRecord* A = Entities.Find(Observer);
	const FNarrativeEntityRecord* B = Entities.Find(Subject);
	if (!A || !B || FactionBiases.IsEmpty())
	{
		return 0.0;
	}

	// Stacked identities sum; the caller clamps.
	double Sum = 0.0;
	for (const FName& FactionA : A->Factions)
	{
		for (const FName& FactionB : B->Factions)
		{
			if (const double* Bias = FactionBiases.Find(TPair<FName, FName>(FactionA, FactionB)))
			{
				Sum += *Bias;
			}
		}
	}
	return Sum;
}

double FNarrativeCampaign::ApprovalOf(const FNarrativeMind& Mind, const FNarrativeEvent& Fact) const
{
	// Approval of what the act means, by the witness's own values, on the axes both are about.
	const FNarrativeEntityRecord* Self = Entities.Find(Mind.Observer);
	if (!Self)
	{
		return 0.0;
	}
	const FNarrativeMask Shared = Self->Mask.Intersect(Fact.Mask);
	if (Shared.IsEmpty())
	{
		return 0.0;
	}

	TArray<double> SelfX;
	TArray<double> Location;
	Shared.Gather(Self->Position, SelfX);
	Shared.Gather(Fact.Location, Location);
	return NarrativeMath::MaskedCosine(SelfX, Location);
}

void FNarrativeCampaign::FlushNotifications()
{
	TArray<FNarrativeEvent> Events = MoveTemp(CommittedNotices);
	TArray<FStanceNotice> Stances = MoveTemp(StanceNotices);
	TArray<FTellNotice> Tells = MoveTemp(TellNotices);
	CommittedNotices.Reset();
	StanceNotices.Reset();
	TellNotices.Reset();

	for (const FNarrativeEvent& Event : Events)
	{
		OnEventCommitted.Broadcast(Event);
	}
	for (const FStanceNotice& Notice : Stances)
	{
		OnStanceDecided.Broadcast(Notice.Observer, Notice.Subject, Notice.Old, Notice.New, Notice.Tick);
	}
	TArray<FPartyNotice> PartyChanges = MoveTemp(PartyNotices);
	PartyNotices.Reset();
	for (const FPartyNotice& Notice : PartyChanges)
	{
		OnPartyChanged.Broadcast(Notice.Member, Notice.bJoined, Notice.Reason);
	}
	TArray<FDuelNotice> Duels = MoveTemp(DuelNotices);
	DuelNotices.Reset();
	for (const FDuelNotice& Notice : Duels)
	{
		OnDuelChanged.Broadcast(Notice.Duel, Notice.bStarted);
	}
	TArray<FSubmissionNotice> SubmissionChanges = MoveTemp(SubmissionNotices);
	SubmissionNotices.Reset();
	for (const FSubmissionNotice& Notice : SubmissionChanges)
	{
		OnSubmissionChanged.Broadcast(Notice.Submission, Notice.bBegan);
	}
	TArray<FPredictionNotice> Predictions = MoveTemp(PredictionNotices);
	PredictionNotices.Reset();
	for (const FPredictionNotice& Notice : Predictions)
	{
		OnPrediction.Broadcast(Notice.Observer, Notice.Prediction);
	}
	for (const FTellNotice& Notice : Tells)
	{
		switch (Notice.Kind)
		{
		case FTellNotice::EKind::Started: OnTellStarted.Broadcast(Notice.Observer, Notice.Subject); break;
		case FTellNotice::EKind::Cancelled: OnTellCancelled.Broadcast(Notice.Observer, Notice.Subject); break;
		case FTellNotice::EKind::Seen: OnWarningSeen.Broadcast(Notice.Observer, Notice.Subject); break;
		}
	}
}
#pragma endregion

#pragma region Reads
NarrativeChoice::FParams FNarrativeCampaign::ChoiceParams(const FNarrativeEntityId& Speaker) const
{
	NarrativeChoice::FParams Params;
	const FNarrativeMind* Mind = Minds.Find(Speaker);
	if (!Mind)
	{
		return Params;
	}

	Params.Eta = FMath::Max(0.0, static_cast<double>(Mind->Sheet.Attentiveness));
	return Params;
}

FNarrativeRelationSnapshot FNarrativeCampaign::ReadRelation(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const
{
	FNarrativeRelationSnapshot Snapshot;
	const FNarrativeRelation* Relation = FindRelation(Observer, Subject);
	if (!Relation)
	{
		return Snapshot;
	}

	Snapshot.bMissing = false;
	Snapshot.AsOfTick = Relation->AsOfTick;
	Snapshot.Affinity = Relation->Affinity;
	Snapshot.Stance = Relation->Stance;
	Snapshot.Revision = Relation->Revision;
	Snapshot.bDecided = Relation->bDecided;
	Snapshot.Regard = GetRegardAtFrontier(Observer, Subject);
	Snapshot.bTellActive = Relation->Tell.bActive;
	Snapshot.bWarningSeen = Relation->Tell.IsReleased();
	return Snapshot;
}

FNarrativeWillingness FNarrativeCampaign::ReadWillingness(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, FName Gate, double DefaultGate, double Sway, double Resistance) const
{
	FNarrativeWillingness Out;
	Out.Relation = ReadRelation(Observer, Subject);
	const FNarrativeMind* Mind = Minds.Find(Observer);
	const bool bHasReading = Mind && !Out.Relation.bMissing && Out.Relation.bDecided;
	if (!bHasReading)
	{
		return Out;
	}

	Out.Reading = Out.Relation.Affinity + Sway;
	Out.Required = Mind->Sheet.GetGate(Gate, DefaultGate) + Resistance;
	Out.Answer = Out.Reading < Out.Required ? ENarrativeWilling::Unwilling : ENarrativeWilling::Willing;
	return Out;
}

FNarrativeAffinityForecast FNarrativeCampaign::ForecastLine(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Speaker, double Strength, int32 Stance, const FVectorND& Location, const FNarrativeMask& Mask) const
{
	const FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeEntityRecord* Self = Entities.Find(Observer);
	if (!Mind || !Self)
	{
		return FNarrativeAffinityForecast();
	}

	FNarrativeEvent Line;
	Line.Location = Location;
	Line.Mask = Mask;

	// The commit's own valuation (CommitLayer): Observer is the line's target, so care is 1 and the mass is its own.
	return ForecastRegardDelta(Observer, Speaker,
		Strength > 0.0 ? NarrativeMath::RegardDelta(Strength, Stance, 1.0, ApprovalOf(*Mind, Line), FMath::Max(1.0, static_cast<double>(Self->Mass))) : 0.0);
}

TOptional<double> FNarrativeCampaign::ReadApproval(const FNarrativeEntityId& Observer, const FVectorND& Location, const FNarrativeMask& Mask) const
{
	const FNarrativeMind* Mind = Minds.Find(Observer);
	if (!Mind)
	{
		return {};
	}
	FNarrativeEvent Act;
	Act.Location = Location;
	Act.Mask = Mask;
	return ApprovalOf(*Mind, Act);
}

FNarrativeAffinityForecast FNarrativeCampaign::ForecastRegardDelta(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Speaker, double RegardDelta) const
{
	FNarrativeAffinityForecast Forecast;
	const FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeRelation* Relation = FindRelation(Observer, Speaker);
	if (!Mind || !Relation || Observer == Speaker)
	{
		return Forecast;
	}

	const FNarrativeMindSheet& Sheet = Mind->Sheet;
	Forecast.RegardDelta = RegardDelta;
	const double RegardNow = GetRegardAtFrontier(Observer, Speaker);
	Forecast.Regard = NarrativeMath::ClipRegard(RegardNow + Forecast.RegardDelta, Sheet.Loyalty);

	// Regard -> affinity -> stance, with position and bias held at the last decision, first without the line and then with it.
	const FNarrativeAffinityParts& Parts = Relation->Parts;
	Forecast.BaselineAffinity = NarrativeMath::CombineAffinity(Parts.Position, RegardNow, Parts.PositionWeight, Parts.RegardWeight, Parts.Bias);
	Forecast.Affinity = NarrativeMath::CombineAffinity(Parts.Position, Forecast.Regard, Parts.PositionWeight, Parts.RegardWeight, Parts.Bias);

	NarrativeMath::FSchmitt Trigger;
	Trigger.HostileThreshold = Sheet.HostileThreshold;
	Trigger.FriendlyThreshold = Sheet.FriendlyThreshold;
	Trigger.Hysteresis = Sheet.Hysteresis;
	Forecast.BaselineStance = NarrativeStance::FromSign(Trigger.Update(NarrativeStance::ToSign(Relation->Stance), Forecast.BaselineAffinity));
	Forecast.Stance = NarrativeStance::FromSign(Trigger.Update(NarrativeStance::ToSign(Forecast.BaselineStance), Forecast.Affinity));
	Forecast.bValid = true;
	return Forecast;
}

int32 FNarrativeCampaign::CountLinesToAffinity(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Speaker, double Strength, int32 Direction, double Goal) const
{
	const FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeRelation* Relation = FindRelation(Observer, Speaker);
	const FNarrativeEntityRecord* Self = Entities.Find(Observer);
	if (!Mind || !Relation || !Self || Strength <= 0.0)
	{
		return INDEX_NONE;
	}

	auto Reached = [Direction, Goal](double Affinity) { return Direction > 0 ? Affinity >= Goal : Affinity < Goal; };
	if (Reached(Relation->Affinity))
	{
		return 0;
	}

	const FNarrativeAffinityParts& Parts = Relation->Parts;
	const double PerLine = Direction * FMath::Max(1.0, static_cast<double>(Self->Mass)) * Strength;
	double Regard = GetRegardAtFrontier(Observer, Speaker);
	for (int32 Lines = 1; ; ++Lines)
	{
		const double Next = NarrativeMath::ClipRegard(Regard + PerLine, Mind->Sheet.Loyalty);
		// Pressed against the cap: more lines can't change anything, so this is the only true "out of reach".
		if (Next == Regard)
		{
			return INDEX_NONE;
		}
		Regard = Next;
		if (Reached(NarrativeMath::CombineAffinity(Parts.Position, Regard, Parts.PositionWeight, Parts.RegardWeight, Parts.Bias)))
		{
			return Lines;
		}
	}
}

const FNarrativeRelation* FNarrativeCampaign::FindRelation(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const
{
	const FNarrativeMind* Mind = Minds.Find(Observer);
	return Mind ? Mind->Relations.Find(Subject) : nullptr;
}

bool FNarrativeCampaign::ReadFirstImpression(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, const FNarrativeMask& Axes,
	TArray<double>& OutMean, TArray<double>& OutVariance) const
{
	OutMean.Reset();
	OutVariance.Reset();
	const FNarrativeEntityRecord* Self = Entities.Find(Observer);
	const FNarrativeEntityRecord* SubjectRecord = Entities.Find(Subject);
	if (!Self || !SubjectRecord)
	{
		return false;
	}

	// The first impression EnsureRelation would form, read without caching the archetype belief:
	// the believer's idea of the subject's archetype, leaning toward itself by π (§4.2).
	const FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeMindSheet Sheet = Mind ? Mind->Sheet : FNarrativeMindSheet();
	const FVectorND* Stereotype = nullptr;
	if (SubjectRecord->Archetype.IsValid())
	{
		Stereotype = Mind ? Mind->ArchetypeBeliefs.Find(SubjectRecord->Archetype) : nullptr;
		if (!Stereotype)
		{
			Stereotype = Sheet.WorldviewOverrides.Find(TSoftObjectPtr<UArchetypeDef>(SubjectRecord->Archetype));
		}
		if (!Stereotype)
		{
			Stereotype = &SubjectRecord->ArchetypeLocation;
		}
	}

	TArray<double> SelfOnAxes;
	TArray<double> StereotypeOnAxes;
	Axes.Gather(Self->Position, SelfOnAxes);
	if (Stereotype)
	{
		Axes.Gather(*Stereotype, StereotypeOnAxes);
	}
	OutMean.SetNumZeroed(Axes.Num());
	const TConstArrayView<double> StereotypeView(StereotypeOnAxes);
	NarrativeMath::FirstImpressionMean(SelfOnAxes, Stereotype ? &StereotypeView : nullptr, Sheet.PriorSelfWeight, OutMean);
	OutVariance.Init(FMath::Square(static_cast<double>(Sheet.PriorSpread)), Axes.Num());
	return true;
}

bool FNarrativeCampaign::ReadBelief(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, const FNarrativeMask& Axes,
	TArray<double>& OutMean, TArray<double>& OutVariance, ENarrativeBeliefSource* OutSource) const
{
	OutMean.Reset();
	OutVariance.Reset();
	const FNarrativeEntityRecord* Self = Entities.Find(Observer);
	const FNarrativeEntityRecord* SubjectRecord = Entities.Find(Subject);
	if (!Self || !SubjectRecord)
	{
		return false;
	}

	if (Observer == Subject)
	{
		Axes.Gather(Self->Position, OutMean);
		OutVariance.SetNumZeroed(OutMean.Num());
		if (OutSource)
		{
			*OutSource = ENarrativeBeliefSource::Self;
		}
		return true;
	}

	const FNarrativeMind* Mind = Minds.Find(Observer);
	ReadFirstImpression(Observer, Subject, Axes, OutMean, OutVariance);

	// What the relation holds overrides it, axis by axis.
	const FNarrativeRelation* Relation = Mind ? Mind->Relations.Find(Subject) : nullptr;
	int32 Held = 0;
	if (Relation)
	{
		for (int32 Index = 0; Index < Axes.Num(); ++Index)
		{
			const TSoftObjectPtr<UNarrativeBasisVector>& Axis = Axes.Axes[Index];
			if (Relation->Mean.GetBasis().Contains(Axis))
			{
				OutMean[Index] = Relation->Mean.GetCoordinate(Axis);
				OutVariance[Index] = FMath::Max(0.0, static_cast<double>(Relation->Variance.GetCoordinate(Axis)));
				++Held;
			}
		}
	}

	if (OutSource)
	{
		*OutSource = !Relation ? ENarrativeBeliefSource::FirstImpression
			: (Held == Axes.Num() ? ENarrativeBeliefSource::Relation : ENarrativeBeliefSource::RelationAndFirstImpression);
	}
	return true;
}

double FNarrativeCampaign::GetRegardAtFrontier(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const
{
	const FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeRelation* Relation = Mind ? Mind->Relations.Find(Subject) : nullptr;
	if (!Relation)
	{
		return 0.0;
	}
	const int64 Now = FMath::Max(Clock.GetFrontier(), Relation->RegardTick);
	return NarrativeMath::DecayRegard(Relation->Regard, NarrativeTime::ToSeconds(Now - Relation->RegardTick), Mind->Sheet.RegardMemory);
}

uint32 FNarrativeCampaign::ComputeStateHash(bool bIncludeClockDebt) const
{
	FBufferArchive Archive;

	// Header and counters: the seed changes every future draw; the id counters every future identity.
	{
		uint64 Seed = Header.Seed;
		FString Preset = Header.PresetId;
		uint32 Namespace = Header.IdNamespace;
		uint64 NextRuntime = Header.NextRuntimeId;
		uint64 Activation = Header.LastActivationId;
		int32 Model = FNarrativeCampaignHeader::ModelVersion;
		Archive << Seed << Preset << Namespace << NextRuntime << Activation << Model;
	}

	// The clock: the frontier, every producer's sequence and hold. Debt only when asked.
	{
		int64 Frontier = Clock.GetFrontier();
		Archive << Frontier;
		for (int32 Index = 0; Index < FNarrativeClock::NumProducers; ++Index)
		{
			const ENarrativeProducer Producer = static_cast<ENarrativeProducer>(Index);
			uint64 Sequence = Clock.GetSequence(Producer);
			bool bHeld = Clock.IsHeld(Producer);
			int64 Watermark = bHeld ? Clock.GetWatermark(Producer) : -1;
			Archive << Sequence << bHeld << Watermark;
		}
		if (bIncludeClockDebt)
		{
			int64 Horizon = Clock.GetHorizon();
			double Remainder = Clock.GetRemainder();
			Archive << Horizon << Remainder;
		}
	}

	// Pending work, in commit order, and the once-only ledgers by identity.
	{
		TArray<int64> Ticks;
		Ingress.GetKeys(Ticks);
		Ticks.Sort();
		for (int64 Tick : Ticks)
		{
			TArray<FNarrativeEvent> Pending = Ingress.FindChecked(Tick);
			Pending.StableSort(&PrecedesInTick);
			Archive << Tick;
			for (const FNarrativeEvent& Fact : Pending)
			{
				WriteStructText(Archive, Fact);
			}
		}

		int32 RunCount = CommittedEventIds.GetRuns().Num();
		Archive << RunCount;
		for (auto Run : CommittedEventIds.GetRuns())
		{
			Archive << Run.First << Run.Last;
		}

		TArray<uint64> Keys;
		Completions.GetKeys(Keys);
		Keys.Sort();
		for (uint64 Key : Keys)
		{
			uint64 EventId = Completions.FindChecked(Key);
			Archive << Key << EventId;
		}
	}

	{
		TArray<TPair<FName, FName>> BiasKeys;
		FactionBiases.GetKeys(BiasKeys);
		BiasKeys.Sort([](const TPair<FName, FName>& A, const TPair<FName, FName>& B)
		{
			return A.Key != B.Key ? A.Key.LexicalLess(B.Key) : A.Value.LexicalLess(B.Value);
		});
		for (const TPair<FName, FName>& Key : BiasKeys)
		{
			FString A = Key.Key.ToString();
			FString B = Key.Value.ToString();
			double Bias = FactionBiases.FindChecked(Key);
			Archive << A << B << Bias;
		}
	}

	// Dialog pairs: opportunity counters key every future hand and reply; novelty memory shapes every future Offer.
	{
		TArray<TTuple<FNarrativeEntityId, FNarrativeEntityId>> Pairs;
		DialogPairs.GetKeys(Pairs);
		Pairs.Sort([](const TTuple<FNarrativeEntityId, FNarrativeEntityId>& A, const TTuple<FNarrativeEntityId, FNarrativeEntityId>& B)
		{
			return A.Key != B.Key ? A.Key.Guid < B.Key.Guid : A.Value.Guid < B.Value.Guid;
		});
		for (const TTuple<FNarrativeEntityId, FNarrativeEntityId>& Key : Pairs)
		{
			const FNarrativeDialogPairState& Pair = DialogPairs.FindChecked(Key);
			FGuid Speaker = Key.Key.Guid;
			FGuid Addressee = Key.Value.Guid;
			uint64 Opportunities = Pair.Opportunities;
			Archive << Speaker << Addressee << Opportunities;
			for (const TArray<FName>& Offer : Pair.RecentOffers)
			{
				TArray<FString> Names;
				for (const FName& Family : Offer)
				{
					Names.Add(Family.ToString());
				}
				Archive << Names;
			}
			// Affinity Gained reads these: two campaigns that differ here would legalize different cards.
			TArray<double> LineAffinities = Pair.LineAffinities;
			Archive << LineAffinities;
			// Once-per-addressee cards said: two campaigns that differ here legalize different cards.
			TArray<FString> Spent;
			for (const FName& Card : Pair.SpentCards)
			{
				Spent.Add(Card.ToString());
			}
			Spent.Sort();
			Archive << Spent;
			// What was last said, and to whom it was put down: two campaigns that differ here legalize different answers.
			uint64 LastAboutRoot = Pair.LastAboutRoot;
			FGuid LastNamedDoer = Pair.LastNamedDoer.Guid;
			int32 LinesSinceLast = Pair.LinesSinceLast;
			Archive << LastAboutRoot << LastNamedDoer << LinesSinceLast;
		}
	}

	// The party, in slot order: membership decides grace, pins and every command (TDD Pattern 20).
	{
		TArray<FGuid> Members;
		for (const FNarrativeEntityId& Member : Party.Members)
		{
			Members.Add(Member.Guid);
		}
		uint32 PartyRevision = Party.Revision;
		bool bEstablished = Party.bEstablished;
		int32 Departures = Party.Departures;
		FGuid Player = Party.PlayerCharacter.Guid;
		bool bProvisional = Party.bProvisional;
		Archive << Members << PartyRevision << bEstablished << Departures << Player << bProvisional;

		// Duels decide who may harm whom, and which blows are sanctioned.
		for (const FNarrativeDuel& Duel : Party.Duels)
		{
			FGuid Challenger = Duel.Challenger.Guid;
			FGuid Challenged = Duel.Challenged.Guid;
			FGuid Loser = Duel.Loser.Guid;
			int64 StartTick = Duel.StartTick;
			int64 EndTick = Duel.EndTick;
			uint8 End = static_cast<uint8>(Duel.End);
			uint64 DuelId = Duel.DuelId;
			FString CodePath = Duel.CodePath;
			Archive << Challenger << Challenged << Loser << StartTick << EndTick << End << DuelId << CodePath;
		}
	}

	// Who is on its knees, and to whom: it decides who may harm whom, and what a killing means.
	for (const FNarrativeEntityId& Loser : SortedKeys(Submissions))
	{
		WriteStructText(Archive, Submissions.FindChecked(Loser));
	}
	for (const FNarrativeSubmission& Mercy : Mercies)
	{
		WriteStructText(Archive, Mercy);
	}

	// Roots and their accounts, by id: what every mind knows happened decides which cards it may say (TDD §7 Root).
	{
		TArray<uint64> RootIds;
		Roots.GetKeys(RootIds);
		RootIds.Sort();
		for (uint64 RootId : RootIds)
		{
			Archive << RootId;
			WriteStructText(Archive, Roots.FindChecked(RootId));
		}
	}

	// Places, and everything owed later: which word sets out when, and what is forgotten when.
	{
		WriteStructText(Archive, PlaceGraph);
		TArray<FString> Closed;
		for (const FName& Door : ClosedDoors)
		{
			Closed.Add(Door.ToString());
		}
		Closed.Sort();
		Archive << Closed;

		for (const FNarrativeScheduledWork& Work : GetScheduledWork())
		{
			WriteStructText(Archive, Work);
		}

		int64 Second = TellSecond;
		int32 Told = TellsThisSecond;
		Archive << Second << Told;
	}

	for (const FNarrativeEntityId& Id : SortedKeys(Entities))
	{
		const FNarrativeEntityRecord& Record = Entities.FindChecked(Id);
		FGuid Guid = Id.Guid;
		FString Place = Record.Place.ToString();
		Archive << Place;
		FString Template = Record.TemplateId.ToString();
		FString Archetype = Record.Archetype.ToString();
		float Mass = Record.Mass;
		uint8 Life = static_cast<uint8>(Record.LifeState);
		bool bIndividual = Record.bIndividual;
		TArray<FString> Factions;
		for (const FName& Faction : Record.Factions)
		{
			Factions.Add(Faction.ToString());
		}
		Archive << Guid << Template << Archetype << Mass << Life << bIndividual << Factions;
		WriteVector(Archive, Record.Position);
		WriteVector(Archive, Record.ArchetypeLocation);
		WriteMask(Archive, Record.Mask);
	}

	for (const FNarrativeEntityId& Observer : SortedKeys(Minds))
	{
		const FNarrativeMind& Mind = Minds.FindChecked(Observer);
		FGuid Guid = Observer.Guid;
		int64 Phase = Mind.PhaseTicks;
		int64 Interval = Mind.IntervalTicks;
		int64 Next = Mind.NextDecisionTick;
		int64 Last = Mind.LastCommittedTick;
		int32 Failures = Mind.CapacityFailures;
		int64 Tells = Mind.TellIndex;
		Archive << Guid << Phase << Interval << Next << Last << Failures << Tells;
		WriteStructText(Archive, Mind.Sheet);

		TArray<FSoftObjectPath> Archetypes;
		Mind.ArchetypeBeliefs.GetKeys(Archetypes);
		Archetypes.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.ToString() < B.ToString(); });
		for (const FSoftObjectPath& Archetype : Archetypes)
		{
			FString Path = Archetype.ToString();
			Archive << Path;
			WriteVector(Archive, Mind.ArchetypeBeliefs.FindChecked(Archetype));
		}

		for (const FNarrativeEntityId& Subject : SortedKeys(Mind.Pins))
		{
			const FNarrativePin& Pin = Mind.Pins.FindChecked(Subject);
			FGuid SubjectGuid = Subject.Guid;
			bool bParty = Pin.bParty;
			int64 Until = Pin.ThreatUntilTick;
			Archive << SubjectGuid << bParty << Until;
		}

		TArray<FNarrativeEntityId> Obligations = Mind.Obligations;
		Obligations.Sort();
		for (const FNarrativeEntityId& Obligation : Obligations)
		{
			FGuid ObligationGuid = Obligation.Guid;
			Archive << ObligationGuid;
		}

		// Which units, not how many: two minds with the same count can disagree about the next completion.
		TArray<uint64> Valued = Sorted(Mind.ValuedUnits);
		Archive << Valued;

		for (const FNarrativeEntityId& Subject : SortedKeys(Mind.Relations))
		{
			const FNarrativeRelation& Relation = Mind.Relations.FindChecked(Subject);
			FGuid SubjectGuid = Subject.Guid;
			double Regard = Relation.Regard;
			int64 RegardTick = Relation.RegardTick;
			int64 NoiseTick = Relation.NoiseTick;
			int64 NoiseIndex = Relation.NoiseIndex;
			int64 Decisions = Relation.DecisionCount;
			double Affinity = Relation.Affinity;
			uint8 Stance = static_cast<uint8>(Relation.Stance);
			int64 AsOf = Relation.AsOfTick;
			uint32 Revision = Relation.Revision;
			bool bDecided = Relation.bDecided;
			int64 Created = Relation.CreatedTick;
			int64 Touched = Relation.LastTouchedTick;
			int32 Flips = Relation.Flips;
			Archive << SubjectGuid << Regard << RegardTick << NoiseTick << NoiseIndex << Decisions << Affinity << Stance << AsOf << Revision
				<< bDecided << Created << Touched << Flips;
			int64 BeliefTick = Relation.BeliefTick;
			int32 Observations = Relation.Observations;
			Archive << BeliefTick << Observations;
			WriteStructText(Archive, Relation.Tell);
			WriteVector(Archive, Relation.Mean);
			WriteVector(Archive, Relation.Variance);
			WriteVector(Archive, Relation.PriorMean);
			WriteVector(Archive, Relation.Noise);
		}
	}

	return FCrc::MemCrc32(Archive.GetData(), Archive.Num());
}
#pragma endregion

#pragma region Game hooks
void FNarrativeCampaign::SetPartyPins(const TArray<FNarrativeEntityId>& Members)
{
	for (TPair<FNarrativeEntityId, FNarrativeMind>& Pair : Minds)
	{
		FNarrativeMind& Mind = Pair.Value;
		const bool bMember = Members.Contains(Pair.Key);
		for (auto It = Mind.Pins.CreateIterator(); It; ++It)
		{
			It.Value().bParty = bMember && Members.Contains(It.Key());
			if (!It.Value().bParty && It.Value().ThreatUntilTick < 0)
			{
				It.RemoveCurrent();
			}
		}
		if (!bMember)
		{
			continue;
		}
		for (const FNarrativeEntityId& Other : Members)
		{
			if (Other != Pair.Key && Other.IsValid())
			{
				Mind.Pins.FindOrAdd(Other).bParty = true;
			}
		}
	}
}

void FNarrativeCampaign::PinThreat(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Source, int64 UntilTick)
{
	if (FNarrativeMind* Mind = Minds.Find(Observer); Mind && Source.IsValid() && Source != Observer)
	{
		FNarrativePin& Pin = Mind->Pins.FindOrAdd(Source);
		Pin.ThreatUntilTick = FMath::Max(Pin.ThreatUntilTick, UntilTick);
	}
}

void FNarrativeCampaign::UnpinThreat(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Source)
{
	FNarrativeMind* Mind = Minds.Find(Observer);
	if (FNarrativePin* Pin = Mind ? Mind->Pins.Find(Source) : nullptr)
	{
		Pin->ThreatUntilTick = -1;
		if (!Pin->bParty)
		{
			Mind->Pins.Remove(Source);
		}
	}
}
#pragma endregion

#pragma region Fixtures
bool FNarrativeCampaign::FixtureSetBelief(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, const FVectorND& Mean, double Spread)
{
	FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeEntityRecord* Self = Entities.Find(Observer);
	if (!Mind || !Self)
	{
		return false;
	}

	FNarrativeRelation* Relation = EnsureRelation(*Mind, Subject, Clock.GetFrontier() + 1);
	if (!Relation)
	{
		return false;
	}

	const double Variance = FMath::Square(Spread);
	for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Self->Mask.Axes)
	{
		Relation->Mean.SetCoordinate(Axis, Mean.GetCoordinate(Axis));
		Relation->Variance.SetCoordinate(Axis, static_cast<float>(Variance));
	}
	Relation->PriorMean = Relation->Mean;
	Relation->BeliefTick = FMath::Max(Relation->BeliefTick, Clock.GetFrontier());
	if (!Relation->bDecided)
	{
		Relation->Affinity = ComputeAffinity(*Mind, *Relation, 0.0, Relation->Parts);
	}
	return true;
}

bool FNarrativeCampaign::FixtureSetSheet(const FNarrativeEntityId& Id, const FNarrativeMindSheet& Sheet, const FNarrativeMask* Mask)
{
	FNarrativeEntityRecord* Record = Entities.Find(Id);
	if (!Record)
	{
		return false;
	}

	if (Mask)
	{
		Record->Mask = WithoutNullAxes(*Mask);
	}

	FNarrativeMindSheet Running = Sheet;
	Running.bHasMind = true;
	if (FNarrativeMind* Mind = Minds.Find(Id))
	{
		Mind->Sheet = Running;
		Mind->ArchetypeBeliefs.Reset();
		const int64 Interval = ToIntervalTicks(Running.DecisionInterval);
		if (Interval != Mind->IntervalTicks)
		{
			Mind->IntervalTicks = Interval;
			Mind->PhaseTicks = static_cast<int64>(NarrativeRng::KeyOf(Id) % static_cast<uint64>(Interval));
			ScheduleFirstDecision(*Mind);
		}
	}
	else
	{
		AddMind(Id, Running);
	}
	return true;
}

bool FNarrativeCampaign::FixtureSetRegard(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, double R)
{
	FNarrativeMind* Mind = Minds.Find(Observer);
	FNarrativeRelation* Relation = Mind ? EnsureRelation(*Mind, Subject, Clock.GetFrontier() + 1) : nullptr;
	if (!Relation)
	{
		return false;
	}
	Relation->Regard = NarrativeMath::ClipRegard(R, Mind->Sheet.Loyalty);
	Relation->RegardTick = Clock.GetFrontier() + 1;
	return true;
}

bool FNarrativeCampaign::FixtureMeet(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject)
{
	FNarrativeMind* Mind = Minds.Find(Observer);
	return Mind && EnsureRelation(*Mind, Subject, Clock.GetFrontier() + 1) != nullptr;
}
#pragma endregion
