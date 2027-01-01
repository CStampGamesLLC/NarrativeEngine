// Copyright Timeless Way Interactive, LLC. All Rights Reserved.

#include "NarrativeCampaign.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

namespace
{
	/* 2 (P1): the party record and the checkpoint id. 1 still loads, with the party left for the game to install. */
	/* 3: dialog pairs carry their line affinities. */
	/* 4 (B0): roots and their accounts. 3 and earlier load with none. */
	/* 5: dialog pairs carry the once-per-addressee cards said. */
	/* 6 (B0-G to I): dialog pairs carry their last line's deed and named doer; events use envelope 2. */
	/* 7 (B0): places, doors and scheduled work; events use envelope 3. */
	/* 8 (P2): submissions; relations carry what they learned; events use envelope 4. */
	/* 9: separate mercies. 10: committed ids in canonical inclusive runs. 11: which completions may be forgotten, oldest first. */
	constexpr int32 CheckpointVersion = 11;
	constexpr int32 MaxRecords = 1000000;
	struct FCheckpointReader : FMemoryReader
	{
		explicit FCheckpointReader(const TArray<uint8>& Bytes) : FMemoryReader(Bytes)
		{
			ArMaxSerializeSize = Bytes.Num();
		}
	};

	int32 Count(FArchive& Ar, int32 SavingCount)
	{
		int32 Value = SavingCount;
		Ar << Value;
		if (Value < 0 || Value > MaxRecords)
		{
			Ar.SetError();
			return 0;
		}
		return Ar.IsError() ? 0 : Value;
	}

	template <typename T> void Record(FArchive& Ar, T& Value)
	{
		T::StaticStruct()->SerializeItem(Ar, &Value, nullptr);
	}

	template <typename T> void Records(FArchive& Ar, TMap<FNarrativeEntityId, T>& Values)
	{
		const int32 Num = Count(Ar, Values.Num());
		if (Ar.IsLoading())
		{
			Values.Reset();
			for (int32 Index = 0; Index < Num && !Ar.IsError(); ++Index)
			{
				FNarrativeEntityId Key;
				T Value;
				Ar << Key.Guid;
				Record(Ar, Value);
				if (!Key.IsValid() || Values.Contains(Key))
				{
					Ar.SetError();
					break;
				}
				Values.Add(Key, MoveTemp(Value));
			}
		}
		else
		{
			for (auto& Entry : Values)
			{
				Ar << Entry.Key.Guid;
				Record(Ar, Entry.Value);
			}
		}
	}

	void Events(FArchive& Ar, TArray<FNarrativeEvent>& Values)
	{
		const int32 Num = Count(Ar, Values.Num());
		if (Ar.IsLoading())
		{
			Values.SetNum(Num);
		}
		for (auto& Value : Values)
		{
			if (Ar.IsError())
			{
				break;
			}
			Record(Ar, Value);
		}
	}

	/* Each envelope only added fields an older fact never needed: what it is about (2), how word of it travels (3), how it was chosen (4). */
	void UpgradeEnvelopes(TArray<FNarrativeEvent>& Pending)
	{
		for (FNarrativeEvent& Fact : Pending)
		{
			const bool bOlder = Fact.EnvelopeVersion >= 1 && Fact.EnvelopeVersion < FNarrativeEvent::SchemaVersion;
			if (bOlder)
			{
				Fact.EnvelopeVersion = FNarrativeEvent::SchemaVersion;
			}
		}
	}
}

void FNarrativeCampaign::SerializeCheckpoint(FArchive& Ar)
{
	uint32 Magic = 0x44424350; // DBCP
	int32 Version = CheckpointVersion;
	int32 ModelVersion = FNarrativeCampaignHeader::ModelVersion;
	Ar << Magic << Version << ModelVersion;
	if (Magic != 0x44424350 || Version < 1 || Version > CheckpointVersion || ModelVersion != FNarrativeCampaignHeader::ModelVersion)
	{
		Ar.SetError();
		return;
	}
	Ar << Header.Seed << Header.PresetId << Header.StoreGeneration << Header.IdNamespace << Header.NextRuntimeId
	   << Header.LastActivationId;
	if (Version >= 2)
	{
		Ar << Header.CheckpointId;
	}
	Clock.SerializeCheckpoint(Ar);
	Records(Ar, Entities);
	Records(Ar, Minds);

	const int32 BiasCount = Count(Ar, FactionBiases.Num());
	if (Ar.IsLoading())
	{
		FactionBiases.Reset();
		for (int32 I = 0; I < BiasCount && !Ar.IsError(); ++I)
		{
			FName A, B;
			double Bias = 0;
			Ar << A << B << Bias;
			if (!FMath::IsFinite(Bias))
			{
				Ar.SetError();
				break;
			}
			FactionBiases.Add({A, B}, Bias);
		}
	}
	else
	{
		for (auto& Entry : FactionBiases)
		{
			Ar << Entry.Key.Key << Entry.Key.Value << Entry.Value;
		}
	}

	const int32 TickCount = Count(Ar, Ingress.Num());
	if (Ar.IsLoading())
	{
		Ingress.Reset();
		for (int32 I = 0; I < TickCount && !Ar.IsError(); ++I)
		{
			int64 Tick = 0;
			Ar << Tick;
			TArray<FNarrativeEvent>& Pending = Ingress.FindOrAdd(Tick);
			Events(Ar, Pending);
			if (Version < 8)
			{
				UpgradeEnvelopes(Pending);
			}
		}
	}
	else
	{
		for (auto& Entry : Ingress)
		{
			Ar << Entry.Key;
			Events(Ar, Entry.Value);
		}
	}
	if (Version < 10)
	{
		TSet<uint64> Legacy;
		Ar << Legacy;
		TArray<uint64> Ordered = Legacy.Array();
		Ordered.Sort();
		for (uint64 Id : Ordered) { CommittedEventIds.Add(Id); }
	}
	else
	{
		const int32 NumRuns = Count(Ar, CommittedEventIds.GetRuns().Num());
		for (int32 Index = 0; Index < NumRuns && !Ar.IsError(); ++Index)
		{
			FNarrativeCommittedIds::FRun Run{};
			if (Ar.IsSaving()) { Run = CommittedEventIds.GetRuns()[Index]; }
			Ar << Run.First << Run.Last;
			if (Ar.IsLoading())
			{
				const auto Producer = static_cast<ENarrativeProducer>(Run.Last >> 56);
				constexpr uint64 Mask = 0x00FFFFFFFFFFFFFFull;
				if (!FNarrativeClock::IsValidProducer(Producer) || (Run.First >> 56) != (Run.Last >> 56)
					|| !(Run.First & Mask) || (Run.Last & Mask) > Clock.GetSequence(Producer)
					|| !CommittedEventIds.Append(Run.First, Run.Last))
				{
					Ar.SetError();
				}
			}
		}
	}
	Ar << Completions;
	if (Version >= 11)
	{
		Ar << CompletionOrder;
	}
	else if (Ar.IsLoading())
	{
		// An older save doesn't say which were named by their producer: it keeps them all, and only what comes after is bounded.
		CompletionOrder.Reset();
	}
	Events(Ar, RecentEvents);

	const int32 PairCount = Count(Ar, DialogPairs.Num());
	if (Ar.IsLoading())
	{
		DialogPairs.Reset();
		for (int32 I = 0; I < PairCount && !Ar.IsError(); ++I)
		{
			FNarrativeEntityId Speaker, Addressee;
			Ar << Speaker.Guid << Addressee.Guid;
			auto& Pair = DialogPairs.FindOrAdd({Speaker, Addressee});
			Ar << Pair.Opportunities << Pair.RecentOffers;
			if (Version >= 3)
			{
				Ar << Pair.LineAffinities;
			}
			if (Version >= 5)
			{
				Ar << Pair.SpentCards;
			}
			if (Version >= 6)
			{
				Ar << Pair.LastAboutRoot << Pair.LastNamedDoer.Guid << Pair.LinesSinceLast;
			}
		}
	}
	else
	{
		for (auto& Entry : DialogPairs)
		{
			Ar << Entry.Key.Key.Guid << Entry.Key.Value.Guid << Entry.Value.Opportunities << Entry.Value.RecentOffers << Entry.Value.LineAffinities;
			Ar << Entry.Value.SpentCards;
			Ar << Entry.Value.LastAboutRoot << Entry.Value.LastNamedDoer.Guid << Entry.Value.LinesSinceLast;
		}
	}

	// The roster by entity id (TDD Pattern 21): a load installs it whole, so it never reads as a join or a departure.
	if (Version >= 2)
	{
		Record(Ar, Party);
	}
	else if (Ar.IsLoading())
	{
		Party = FNarrativePartyRecord();
	}

	// Remembered deeds and who knows them (TDD §7 Root). The holder index is derived, rebuilt by the import.
	if (Version >= 4)
	{
		const int32 RootCount = Count(Ar, Roots.Num());
		if (Ar.IsLoading())
		{
			Roots.Reset();
			for (int32 I = 0; I < RootCount && !Ar.IsError(); ++I)
			{
				uint64 RootId = 0;
				FNarrativeRoot Root;
				Ar << RootId;
				Record(Ar, Root);
				// A root is keyed by its own deed's id, once.
				const bool bUnnamed = RootId == 0;
				const bool bMismatched = RootId != Root.RootId;
				const bool bRepeated = Roots.Contains(RootId);
				if (bUnnamed || bMismatched || bRepeated)
				{
					Ar.SetError();
					break;
				}

				Roots.Add(RootId, MoveTemp(Root));
			}
		}
		else
		{
			TArray<uint64> RootIds;
			Roots.GetKeys(RootIds);
			RootIds.Sort();
			for (uint64 RootId : RootIds)
			{
				Ar << RootId;
				Record(Ar, Roots.FindChecked(RootId));
			}
		}
	}
	else if (Ar.IsLoading())
	{
		Roots.Reset();
	}

	// Places and what is owed later. Older saves had neither; the game installs its graph after the load either way.
	if (Version >= 7)
	{
		Record(Ar, PlaceGraph);
		Ar << ClosedDoors << TellSecond << TellsThisSecond;

		const int32 WorkCount = Count(Ar, ScheduledWork.Num());
		if (Ar.IsLoading())
		{
			ScheduledWork.SetNum(WorkCount);
		}
		for (FNarrativeScheduledWork& Work : ScheduledWork)
		{
			if (Ar.IsError())
			{
				break;
			}

			Record(Ar, Work);
		}
	}

	// Who has given up a fight, and to whom.
	if (Version >= 8)
	{
		Records(Ar, Submissions);
	}
	else if (Ar.IsLoading())
	{
		Submissions.Reset();
	}

	// Who was spared, and by whom. Version 8 kept them among the submissions.
	if (Version >= 9)
	{
		const int32 NumMercies = Count(Ar, Mercies.Num());
		if (Ar.IsLoading())
		{
			Mercies.SetNum(NumMercies);
		}
		for (FNarrativeSubmission& Mercy : Mercies)
		{
			if (Ar.IsError())
			{
				break;
			}

			Record(Ar, Mercy);
		}
	}
	else if (Ar.IsLoading())
	{
		Mercies.Reset();
		for (auto It = Submissions.CreateIterator(); It; ++It)
		{
			if (It->Value.IsActive())
			{
				continue;
			}

			Mercies.Add(It->Value);
			It.RemoveCurrent();
		}
	}
}

bool FNarrativeCampaign::ExportCheckpoint(TArray<uint8>& Bytes, uint64* OutCheckpointId) const
{
	if (bPumping || !Reserved.IsEmpty())
	{
		return false;
	}
	Bytes.Reset();
	FMemoryWriter Writer(Bytes);
	FObjectAndNameAsStringProxyArchive Archive(Writer, false);
	FNarrativeCampaign* Mutable = const_cast<FNarrativeCampaign*>(this);
	// A fresh id per export, unique across save branches (two saves played on from one load never share one): the game
	// save keeps it beside its actor half, and a load refuses a pair that disagrees. Not narrative truth, so never hashed.
	const FGuid Unique = FGuid::NewGuid();
	Mutable->Header.CheckpointId = ((static_cast<uint64>(Unique.A) << 32) | Unique.B) ^ ((static_cast<uint64>(Unique.C) << 32) | Unique.D);
	if (Mutable->Header.CheckpointId == 0)
	{
		Mutable->Header.CheckpointId = 1;
	}
	if (OutCheckpointId)
	{
		*OutCheckpointId = Header.CheckpointId;
	}
	Mutable->SerializeCheckpoint(Archive);
	return !Archive.IsError() && Bytes.Num() <= 64 * 1024 * 1024;
}

bool FNarrativeCampaign::ImportCheckpoint(const TArray<uint8>& Bytes, FString& Error, uint64 ExpectedCheckpointId)
{
	if (bPumping || Bytes.IsEmpty() || Bytes.Num() > 64 * 1024 * 1024)
	{
		Error = TEXT("Campaign checkpoint is missing, too large, or the campaign is committing.");
		return false;
	}
	FNarrativeCampaign Candidate;
	FCheckpointReader Reader(Bytes);
	FObjectAndNameAsStringProxyArchive Archive(Reader, false);
	Candidate.SerializeCheckpoint(Archive);
	if (Archive.IsError() || Reader.Tell() != Bytes.Num())
	{
		Error = TEXT("Campaign checkpoint is invalid or has an unsupported version.");
		return false;
	}
	for (const auto& Pair : Candidate.Entities)
	{
		if (Pair.Key != Pair.Value.Id || !Pair.Value.Position.IsValid() || !Pair.Value.ArchetypeLocation.IsValid())
		{
			Error = TEXT("Campaign checkpoint contains an invalid entity.");
			return false;
		}
	}
	for (uint64 Key : Candidate.CompletionOrder)
	{
		if (!Candidate.Completions.Contains(Key))
		{
			Error = TEXT("Campaign checkpoint orders a completion it doesn't hold.");
			return false;
		}
	}
	for (auto& Pair : Candidate.Minds)
	{
		FNarrativeMind& Units = Pair.Value;
		if (Units.ValuedOrder.IsEmpty())
		{
			// Saved before units were ordered. Any order does: only units nothing can bring back are ever forgotten.
			Units.ValuedOrder = Units.ValuedUnits.Array();
			Units.ValuedOrder.Sort();
		}
		if (Units.ValuedOrder.Num() != Units.ValuedUnits.Num() || Units.ValuedOrder.ContainsByPredicate([&Units](uint64 Unit) { return !Units.ValuedUnits.Contains(Unit); }))
		{
			Error = TEXT("Campaign checkpoint holds an invalid valuation ledger.");
			return false;
		}
		if (!Candidate.Entities.Contains(Pair.Key) || Pair.Key != Pair.Value.Observer || Pair.Value.IntervalTicks <= 0)
		{
			Error = TEXT("Campaign checkpoint contains an invalid mind.");
			return false;
		}
		for (const auto& Relation : Pair.Value.Relations)
		{
			const auto& Value = Relation.Value;
			if (Relation.Key != Value.Subject || !Value.Mean.IsValid() || !Value.Variance.IsValid() ||
				!Value.Noise.IsValid() || !Value.PriorMean.IsValid() || !FMath::IsFinite(Value.Regard) ||
				!FMath::IsFinite(Value.Affinity))
			{
				Error = TEXT("Campaign checkpoint contains an invalid relation.");
				return false;
			}
		}
	}
	if (ExpectedCheckpointId != 0 && Candidate.Header.CheckpointId != ExpectedCheckpointId)
	{
		Error = TEXT("Campaign checkpoint belongs to a different save than its actor state.");
		return false;
	}
	for (const FNarrativeEntityId& Member : Candidate.Party.Members)
	{
		if (!Candidate.Entities.Contains(Member) || Candidate.Party.Members.FilterByPredicate([&Member](const FNarrativeEntityId& Id) { return Id == Member; }).Num() != 1)
		{
			Error = TEXT("Campaign checkpoint's party names an unknown or repeated member.");
			return false;
		}
	}
	TSet<uint64> DuelIds;
	for (const FNarrativeDuel& Duel : Candidate.Party.Duels)
	{
		// An ended duel may outlive a member's departure, but one still fought is between two members, or under a code.
		if (!Candidate.Entities.Contains(Duel.Challenger) || !Candidate.Entities.Contains(Duel.Challenged) || Duel.Challenger == Duel.Challenged
			|| (Duel.DuelId == 0 && !Duel.CodePath.IsEmpty())
			|| Duel.DuelId > Candidate.Header.LastActivationId || (Duel.DuelId && DuelIds.Contains(Duel.DuelId))
			|| (Duel.IsActive() && Duel.CodePath.IsEmpty() && !Candidate.AreCoMembers(Duel.Challenger, Duel.Challenged)))
		{
			Error = TEXT("Campaign checkpoint's party holds an invalid duel.");
			return false;
		}
		DuelIds.Add(Duel.DuelId);
	}
	for (const auto& Pair : Candidate.Submissions)
	{
		const bool bKnown = Candidate.Entities.Contains(Pair.Key) && Candidate.Entities.Contains(Pair.Value.Victor);
		if (!bKnown || Pair.Key != Pair.Value.Loser || !Pair.Value.IsActive())
		{
			Error = TEXT("Campaign checkpoint holds an invalid submission.");
			return false;
		}
	}
	for (const FNarrativeSubmission& Mercy : Candidate.Mercies)
	{
		const bool bKnown = Candidate.Entities.Contains(Mercy.Loser) && Candidate.Entities.Contains(Mercy.Victor);
		if (!bKnown || Mercy.End != ENarrativeSubmissionEnd::Spared)
		{
			Error = TEXT("Campaign checkpoint holds an invalid mercy.");
			return false;
		}
	}
	for (const auto& Pair : Candidate.Roots)
	{
		for (const FNarrativeAccount& Account : Pair.Value.Accounts)
		{
			const bool bKnownHolder = Candidate.Entities.Contains(Account.Holder);
			const bool bFiniteConfidence = FMath::IsFinite(Account.Confidence);
			if (!bKnownHolder || !bFiniteConfidence)
			{
				Error = TEXT("Campaign checkpoint holds a root with an invalid account.");
				return false;
			}
		}
	}
	for (const auto& Tick : Candidate.Ingress)
	{
		for (const auto& Event : Tick.Value)
		{
			if (Tick.Key <= Candidate.Clock.GetFrontier() || Event.OccurrenceTick != Tick.Key ||
				Event.EnvelopeVersion != FNarrativeEvent::SchemaVersion ||
				Event.Producer >= FNarrativeClock::NumProducers || !Event.Location.IsValid())
			{
				Error = TEXT("Campaign checkpoint contains invalid pending work.");
				return false;
			}
		}
	}
	for (const FNarrativeScheduledWork& Work : Candidate.ScheduledWork)
	{
		const bool bTell = Work.Kind == ENarrativeWorkKind::Tell;
		const bool bNamed = bTell ? Candidate.Minds.Contains(Work.Holder) : Work.RootId != 0;
		const bool bAhead = Work.DueTick > Candidate.Clock.GetFrontier();
		if (!bNamed || !bAhead)
		{
			Error = TEXT("Campaign checkpoint contains invalid scheduled work.");
			return false;
		}
	}
	Header = MoveTemp(Candidate.Header);
	Clock = MoveTemp(Candidate.Clock);
	Entities = MoveTemp(Candidate.Entities);
	Minds = MoveTemp(Candidate.Minds);
	FactionBiases = MoveTemp(Candidate.FactionBiases);
	Ingress = MoveTemp(Candidate.Ingress);
	CommittedEventIds = MoveTemp(Candidate.CommittedEventIds);
	Completions = MoveTemp(Candidate.Completions);
	CompletionOrder = MoveTemp(Candidate.CompletionOrder);
	RecentEvents = MoveTemp(Candidate.RecentEvents);
	DialogPairs = MoveTemp(Candidate.DialogPairs);
	Roots = MoveTemp(Candidate.Roots);
	RebuildRootIndex();
	Party = MoveTemp(Candidate.Party);
	Submissions = MoveTemp(Candidate.Submissions);
	Mercies = MoveTemp(Candidate.Mercies);
	PlaceGraph = MoveTemp(Candidate.PlaceGraph);
	ClosedDoors = MoveTemp(Candidate.ClosedDoors);
	TellSecond = Candidate.TellSecond;
	TellsThisSecond = Candidate.TellsThisSecond;
	ScheduledWork = MoveTemp(Candidate.ScheduledWork);
	ScheduledWork.Heapify();
	RebuildWordIndex();
	// A save from before word travelled, or from a preset without it, has none scheduled.
	ScheduleMissingWork();
	PartyNotices.Reset();
	DuelNotices.Reset();
	PredictionNotices.Reset();
	SubmissionNotices.Reset();
	// A tell against a member whose world warning was seen before the save plays again before anyone strikes (Pattern 21).
	for (TPair<FNarrativeEntityId, FNarrativeMind>& Mind : Minds)
	{
		for (TPair<FNarrativeEntityId, FNarrativeRelation>& Relation : Mind.Value.Relations)
		{
			FNarrativeTell& Tell = Relation.Value.Tell;
			Tell.bWarningReplayDue = Tell.bActive && Tell.bWarningSeen && IsPartyMember(Relation.Key);
		}
	}
	CurrentBeat = nullptr;
	Reserved.Reset();
	StanceNotices.Reset();
	TellNotices.Reset();
	CommittedNotices.Reset();
	Stats = FNarrativeCampaignStats(); // Telemetry belongs to this run, not narrative truth.
	return true;
}
