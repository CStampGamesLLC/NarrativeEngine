// Places and word of deeds (TDD Patterns 22-23): who can meet whom, what they pass on, when it arrives, and when a deed is
// forgotten. The rest of the campaign is NarrativeCampaign.cpp.

#include "NarrativeWord.h"

#include "Algo/BinarySearch.h"
#include "NarrativeCampaign.h"
#include "NarrativeRng.h"

namespace
{
	/* Lanes of one chance to tell, keyed by the teller's TellIndex. */
	constexpr uint64 GapLane = 0;
	constexpr uint64 WhetherLane = 1;
	constexpr uint64 WhomLane = 2;

	int64 ToWaitTicks(double Seconds)
	{
		const int64 Ticks = NarrativeTime::FromSeconds(Seconds);
		return FMath::Max<int64>(1, Ticks);
	}
}

bool FNarrativeScheduledWork::operator<(const FNarrativeScheduledWork& Other) const
{
	if (DueTick != Other.DueTick)
	{
		return DueTick < Other.DueTick;
	}

	if (Kind != Other.Kind)
	{
		return Kind < Other.Kind;
	}

	if (Holder != Other.Holder)
	{
		return Holder < Other.Holder;
	}

	return RootId < Other.RootId;
}

#pragma region Places
void FNarrativeCampaign::SetPlaceGraph(const FNarrativePlaceGraph& InGraph)
{
	PlaceGraph = InGraph;
	for (TPair<FNarrativeEntityId, FNarrativeEntityRecord>& Pair : Entities)
	{
		const bool bGone = !PlaceGraph.Places.Contains(Pair.Value.Place);
		if (bGone)
		{
			Pair.Value.Place = NAME_None;
		}
	}
}

bool FNarrativeCampaign::SetEntityPlace(const FNarrativeEntityId& Id, FName Place)
{
	FNarrativeEntityRecord* Record = Entities.Find(Id);
	if (!Record)
	{
		return false;
	}

	const bool bKnownPlace = Place.IsNone() || PlaceGraph.Places.Contains(Place);
	if (!bKnownPlace)
	{
		return false;
	}

	Record->Place = Place;
	return true;
}

void FNarrativeCampaign::SetDoorOpen(FName Door, bool bOpen)
{
	if (Door.IsNone())
	{
		return;
	}

	if (bOpen)
	{
		ClosedDoors.Remove(Door);
	}
	else
	{
		ClosedDoors.Add(Door);
	}
}
#pragma endregion

#pragma region Word of deeds
void FNarrativeCampaign::SetWordSettings(const FNarrativeWordSettings& InSettings)
{
	const bool bTurnedOn = InSettings.bEnabled && !Word.bEnabled;
	Word = InSettings;
	if (bTurnedOn)
	{
		ScheduleMissingWork();
	}
}

void FNarrativeCampaign::SetPartyPlayerCharacter(const FNarrativeEntityId& Id)
{
	if (Party.PlayerCharacter == Id)
	{
		return;
	}

	Party.PlayerCharacter = Id;
	// Whoever the player was is its own again, and may have something to tell.
	ScheduleMissingWork();
}

TArray<FNarrativeScheduledWork> FNarrativeCampaign::GetScheduledWork() const
{
	TArray<FNarrativeScheduledWork> Out = ScheduledWork;
	Out.Sort();
	return Out;
}

void FNarrativeCampaign::Schedule(const FNarrativeScheduledWork& Work)
{
	ScheduledWork.HeapPush(Work);
}

void FNarrativeCampaign::ScheduleMissingWork()
{
	if (!Word.bEnabled)
	{
		return;
	}

	// Deeds remembered, or due to be forgotten, while word didn't travel have no horizon: theirs starts now.
	const int64 Now = Clock.GetHorizon();
	for (TPair<uint64, FNarrativeRoot>& Pair : Roots)
	{
		if (Pair.Value.HorizonTick == MAX_int64)
		{
			SetHorizon(Pair.Value, Now);
		}
	}

	for (const TPair<FNarrativeEntityId, FNarrativeMind>& Pair : Minds)
	{
		ScheduleTell(Pair.Key, Now);
	}
}

void FNarrativeCampaign::SetHorizon(FNarrativeRoot& Root, int64 Tick)
{
	if (!Word.bEnabled)
	{
		return;
	}

	Root.HorizonTick = Tick + ToWaitTicks(Word.Horizon);

	FNarrativeScheduledWork Expiry;
	Expiry.Kind = ENarrativeWorkKind::ExpireRoot;
	Expiry.RootId = Root.RootId;
	Expiry.DueTick = Root.HorizonTick + 1;
	Schedule(Expiry);
}

void FNarrativeCampaign::RunScheduledWork(int64 Tick)
{
	// Nothing here schedules work for this same tick, so this ends.
	while (!ScheduledWork.IsEmpty() && ScheduledWork.HeapTop().DueTick <= Tick)
	{
		FNarrativeScheduledWork Work;
		ScheduledWork.HeapPop(Work, EAllowShrinking::No);
		switch (Work.Kind)
		{
		case ENarrativeWorkKind::ExpireRoot:
			ExpireRoot(Tick, Work.RootId);
			break;
		case ENarrativeWorkKind::Tell:
			TakeTellChance(Tick, Work.Holder);
			break;
		default:
			break;
		}
	}
}

bool FNarrativeCampaign::CanTell(const FNarrativeEntityId& Holder) const
{
	// The player's own character says only what the player has it say (Pattern 15).
	if (Holder == Party.PlayerCharacter || !Minds.Contains(Holder))
	{
		return false;
	}

	const FNarrativeEntityRecord* Record = Entities.Find(Holder);
	return Record && Record->LifeState == ENarrativeLifeState::Alive;
}

double FNarrativeCampaign::ReadSalience(const FNarrativeAccount& Account, int64 Tick) const
{
	const double Age = NarrativeTime::ToSeconds(FMath::Max<int64>(0, Tick - Account.SalienceTick));
	const double Memory = FMath::Max(1.0, Word.SalienceMemory);
	return Account.Salience * FMath::Exp(-Age / Memory);
}

double FNarrativeCampaign::DeedSalience(const FNarrativeRoot& Root) const
{
	const double Unit = FMath::Max(UE_DOUBLE_SMALL_NUMBER, Word.SalienceUnit);
	return FMath::Min(Root.Salience / Unit, Word.MaxSalience);
}

void FNarrativeCampaign::GiveNews(FNarrativeAccount& Account, double Salience, int64 Tick)
{
	Account.Salience = static_cast<float>(Salience);
	Account.SalienceTick = Tick;
	ScheduleTell(Account.Holder, Tick);
}

bool FNarrativeCampaign::IsNews(const FNarrativeEntityId& Holder, uint64 RootId, int64 Tick, double& OutSalience) const
{
	const FNarrativeRoot* Root = Roots.Find(RootId);
	if (!Root || Tick > Root->HorizonTick)
	{
		return false;
	}

	// No one spreads word of what they did themselves: owning up is a line (Claim).
	const FNarrativeAccount* Account = Root->FindAccount(Holder);
	const bool bOwnDeed = Account && Account->BelievedDoer == Holder;
	if (!Account || bOwnDeed || Account->Hops >= Word.MaxHops)
	{
		return false;
	}

	OutSalience = ReadSalience(*Account, Tick);
	return OutSalience > Word.SalienceFloor;
}

void FNarrativeCampaign::GatherNews(const FNarrativeEntityId& Holder, int64 Tick, TArray<TPair<uint64, double>>& OutNews) const
{
	for (const uint64 RootId : GetHeldRoots(Holder))
	{
		double Salience = 0.0;
		if (IsNews(Holder, RootId, Tick, Salience))
		{
			OutNews.Emplace(RootId, Salience);
		}
	}

	// Of two that matter as much, the older first.
	OutNews.StableSort([](const TPair<uint64, double>& A, const TPair<uint64, double>& B)
	{
		return A.Value > B.Value;
	});
}

void FNarrativeCampaign::ScheduleChance(const FNarrativeEntityId& Holder, int64 DueTick)
{
	FNarrativeScheduledWork Chance;
	Chance.Kind = ENarrativeWorkKind::Tell;
	Chance.Holder = Holder;
	Chance.DueTick = DueTick;
	Schedule(Chance);
	TellsScheduled.Add(Holder);
}

void FNarrativeCampaign::ScheduleTell(const FNarrativeEntityId& Holder, int64 Tick)
{
	if (!Word.bEnabled || TellsScheduled.Contains(Holder) || !CanTell(Holder))
	{
		return;
	}

	const bool bHasNews = GetHeldRoots(Holder).ContainsByPredicate([this, &Holder, Tick](uint64 RootId)
	{
		double Salience = 0.0;
		return IsNews(Holder, RootId, Tick, Salience);
	});
	if (!bHasNews)
	{
		return;
	}

	// Chances fall at random, as meetings do: a keyed exponential gap.
	const FNarrativeMind& Mind = Minds.FindChecked(Holder);
	const NarrativeRng::FKey Draw(Header.Seed, Holder, FNarrativeEntityId(), ENarrativeRngPurpose::Tell, static_cast<uint64>(Mind.TellIndex));
	const double Gap = -FMath::Loge(Draw.Uniform(GapLane)) * Word.TellInterval;
	ScheduleChance(Holder, Tick + ToWaitTicks(Gap));
}

void FNarrativeCampaign::GatherListeners(const FNarrativeEntityId& Teller, const FNarrativeRoot& Root, TArray<TPair<FNarrativeEntityId, int64>>& OutListeners) const
{
	const FNarrativeEntityRecord* TellerRecord = Entities.Find(Teller);
	const FNarrativeAccount* Account = Root.FindAccount(Teller);
	if (!TellerRecord || !Account || TellerRecord->Place.IsNone())
	{
		return;
	}

	// Contact is a shared place, or one open link: every step of a story's way is one of these.
	const FName Here = TellerRecord->Place;
	TMap<FName, TOptional<int64>, TInlineSetAllocator<16>> Reach;
	Reach.Add(Here, ToWaitTicks(Word.LocalTellSeconds));

	for (const TPair<FNarrativeEntityId, FNarrativeMind>& Pair : Minds)
	{
		const FNarrativeEntityId& Listener = Pair.Key;
		// Not whoever is said to have done it or had it done to them, not whoever told the teller, and not the player's
		// character: what the player knows, they must have heard.
		const bool bInIt = Listener == Account->BelievedDoer || Listener == Root.Payload.Target;
		const bool bSource = Listener == Account->Teller || Listener == Party.PlayerCharacter;
		if (Listener == Teller || bInIt || bSource)
		{
			continue;
		}

		const FNarrativeEntityRecord* Record = Entities.Find(Listener);
		const bool bCanHear = Record && Record->LifeState == ENarrativeLifeState::Alive && !Record->Place.IsNone();
		if (!bCanHear)
		{
			continue;
		}

		const TOptional<int64>* Known = Reach.Find(Record->Place);
		const TOptional<int64> Ticks = Known ? *Known : Reach.Add(Record->Place, PlaceGraph.FindTravelTicks(Here, Record->Place, ClosedDoors));
		if (!Ticks.IsSet())
		{
			continue;
		}

		if (TellsUnderWay.Contains(TPair<uint64, FNarrativeEntityId>(Root.RootId, Listener)))
		{
			continue;
		}

		OutListeners.Emplace(Listener, Ticks.GetValue());
	}

	OutListeners.Sort([](const TPair<FNarrativeEntityId, int64>& A, const TPair<FNarrativeEntityId, int64>& B)
	{
		return A.Key < B.Key;
	});
}

bool FNarrativeCampaign::IsTellRateSpent(int64 Second) const
{
	return Second == TellSecond && TellsThisSecond >= Word.MaxTellsPerSecond;
}

void FNarrativeCampaign::TakeTellChance(int64 Tick, const FNarrativeEntityId& Holder)
{
	TellsScheduled.Remove(Holder);
	if (!Word.bEnabled || !CanTell(Holder))
	{
		return;
	}

	// Over the rate the chance itself waits, with the same draws, before it looks for anyone to tell: late, never lost.
	const int64 Second = Tick / NarrativeTime::TicksPerSecond;
	if (IsTellRateSpent(Second))
	{
		ScheduleChance(Holder, (Second + 1) * NarrativeTime::TicksPerSecond);
		++Stats.TellsDelayed;
		return;
	}

	TArray<TPair<uint64, double>> News;
	GatherNews(Holder, Tick, News);
	if (News.IsEmpty())
	{
		return;
	}

	// What matters most to them and has someone here to hear it: a story everyone here is part of keeps no other back.
	FNarrativeMind& Mind = Minds.FindChecked(Holder);
	const NarrativeRng::FKey Draw(Header.Seed, Holder, FNarrativeEntityId(), ENarrativeRngPurpose::Tell, static_cast<uint64>(Mind.TellIndex));
	const double Whether = Draw.Uniform(WhetherLane);
	const double Whom = Draw.Uniform(WhomLane);
	for (const TPair<uint64, double>& Story : News)
	{
		FNarrativeRoot& Root = Roots.FindChecked(Story.Key);
		if (TellStory(Tick, Holder, Root, Story.Value, Whether, Whom))
		{
			break;
		}
	}

	++Mind.TellIndex;
	ScheduleTell(Holder, Tick);
}

bool FNarrativeCampaign::TellStory(int64 Tick, const FNarrativeEntityId& Teller, FNarrativeRoot& Root, double Salience, double Whether, double Whom)
{
	// The more it matters to them, the likelier: how much there is to tell, and how they feel about who did it.
	FNarrativeAccount& Account = *Root.FindAccount(Teller);
	const double Feeling = FMath::Abs(GetRegardAtFrontier(Teller, Account.BelievedDoer));
	const double Chance = FMath::Min(Word.MaxTellChance, Word.TellRate * Salience * (1.0 + Feeling));
	if (Whether >= Chance)
	{
		return false;
	}

	TArray<TPair<FNarrativeEntityId, int64>> Listeners;
	GatherListeners(Teller, Root, Listeners);
	if (Listeners.IsEmpty())
	{
		return false;
	}

	const bool bFull = TellsUnderWay.Num() >= Word.MaxTellsUnderWay;
	if (bFull)
	{
		++Stats.TellsRefused;
		UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] %s's word of '%s' is refused: %d tellings are already on their way."), Tick, *Teller.ToShortString(), *Root.Payload.Label, TellsUnderWay.Num());
		return true;
	}

	const int32 Drawn = FMath::FloorToInt32(Whom * Listeners.Num());
	const int32 Pick = FMath::Clamp(Drawn, 0, Listeners.Num() - 1);
	SendWord(Tick, Teller, Root, Account, Salience, Listeners[Pick].Key, Listeners[Pick].Value);
	Account.Salience = static_cast<float>(Salience * Word.TellDecay);
	Account.SalienceTick = Tick;

	const int64 Second = Tick / NarrativeTime::TicksPerSecond;
	if (Second != TellSecond)
	{
		TellSecond = Second;
		TellsThisSecond = 0;
	}

	++TellsThisSecond;
	return true;
}

void FNarrativeCampaign::SendWord(int64 Tick, const FNarrativeEntityId& Teller, const FNarrativeRoot& Root, const FNarrativeAccount& Account, double Salience, const FNarrativeEntityId& Listener, int64 TravelTicks)
{
	// What the teller holds now is what arrives, whatever they come to think meanwhile.
	FNarrativeEvent Report;
	Report.Kind = ENarrativeEventKind::Report;
	Report.Instigator = Teller;
	Report.Target = Listener;
	Report.OccurrenceTick = Tick + TravelTicks;
	Report.SentTick = Tick;
	Report.RootId = Root.RootId;
	Report.ParentId = Account.ReportId != 0 ? Account.ReportId : Root.RootId;
	Report.AboutRoot = Root.RootId;
	Report.NamedDoer = Account.BelievedDoer;
	Report.NamedGroup = Account.BelievedGroup;
	Report.Hops = Account.Hops + 1;
	Report.Salience = static_cast<float>(Salience);
	Report.Place = Entities.FindChecked(Teller).Place;
	Report.ToPlace = Entities.FindChecked(Listener).Place;
	Report.Label = FString::Printf(TEXT("word of '%s'"), *Root.Payload.Label);

	FNarrativeRecipient& Recipient = Report.Recipients.AddDefaulted_GetRef();
	Recipient.Id = Listener;
	Recipient.Channel = ENarrativeChannel::Addressed;

	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s sends word of root %llu to %s, %s to %s, due %lld."), Tick, *Teller.ToShortString(), Root.RootId, *Listener.ToShortString(),
		*Report.Place.ToString(), *Report.ToPlace.ToString(), Report.OccurrenceTick);
	SubmitFact(MoveTemp(Report), ENarrativeProducer::Scheduler);
	TellsUnderWay.Add(TPair<uint64, FNarrativeEntityId>(Root.RootId, Listener));
	++Stats.TellsSent;
}

FNarrativeTestimony FNarrativeTestimony::FromWords(const FNarrativeEvent& Words, int64 ArrivedTick)
{
	FNarrativeTestimony Said;
	Said.Step.ReportId = Words.EventId;
	Said.Step.Teller = Words.Instigator;
	Said.Step.Listener = Words.Target;
	Said.Step.FromPlace = Words.Place;
	Said.Step.ToPlace = Words.Place;
	Said.Step.SentTick = Words.OccurrenceTick;
	Said.Step.ArrivedTick = ArrivedTick;
	Said.Step.Hops = Words.Hops;
	Said.NamedDoer = Words.NamedDoer;
	Said.NamedGroup = Words.NamedGroup;
	return Said;
}

void FNarrativeCampaign::ReconcileReport(int64 Tick, FNarrativeEvent& Report, double& OutWeight)
{
	const FNarrativeEntityId Listener = Report.Target;
	TellsUnderWay.Remove(TPair<uint64, FNarrativeEntityId>(Report.AboutRoot, Listener));

	// Forgotten, or too old to be news by the time it got here: its root is gone, or its horizon says so.
	FNarrativeRoot* Root = Roots.Find(Report.AboutRoot);
	const bool bStale = !Root || Tick > Root->HorizonTick;
	const FNarrativeMind* Mind = Minds.Find(Listener);
	const FNarrativeEntityRecord* Record = Entities.Find(Listener);
	const bool bHeard = Mind && Record && Record->LifeState == ENarrativeLifeState::Alive;
	if (bStale || !bHeard)
	{
		++Stats.TellsStale;
		UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s comes to nothing: %s."), Tick, *Report.Label, bStale ? TEXT("the deed is past its horizon") : TEXT("no one is there to hear it"));
		return;
	}

	OutWeight = ReadReportWeight(Listener, Report.Instigator, Report.Hops);
	FNarrativeTestimony Said = FNarrativeTestimony::FromWords(Report, Tick);
	Said.Step.ParentId = Report.ParentId == Report.RootId ? 0 : Report.ParentId;
	Said.Step.ToPlace = Report.ToPlace;
	Said.Step.SentTick = Report.SentTick;
	Said.Confidence = static_cast<float>(OutWeight);
	Said.Salience = Report.Salience;
	const ENarrativeClaimResult Result = WeighWord(Tick, *Mind, *Root, Said);
	// Someone who saw otherwise isn't being lied to: the teller only passes on what they were told.
	Report.ClaimResult = Result == ENarrativeClaimResult::Caught ? ENarrativeClaimResult::Doubted : Result;

	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s hears %s from %s (hop %d, weight %.3f): %s."), Tick, *Listener.ToShortString(), *Report.Label, *Report.Instigator.ToShortString(),
		Report.Hops, OutWeight, LexToString(Report.ClaimResult));
}

bool FNarrativeCampaign::MakeRetoldDeed(const FNarrativeEvent& Report, FNarrativeEvent& OutDeed) const
{
	// Only an account that now blames who the report does moves regard; doubted word moves none.
	const bool bTaken = Report.ClaimResult == ENarrativeClaimResult::Told || Report.ClaimResult == ENarrativeClaimResult::Believed
		|| Report.ClaimResult == ENarrativeClaimResult::Confirmed;
	const FNarrativeRoot* Root = Roots.Find(Report.AboutRoot);
	if (!bTaken || !Root || !Report.NamedDoer.IsValid())
	{
		return false;
	}

	const FNarrativeRootPayload& Payload = Root->Payload;
	if (Payload.Strength <= 0.f || Payload.ValuationUnitId == 0)
	{
		return false;
	}

	OutDeed = Report;
	OutDeed.Kind = Payload.Kind;
	OutDeed.Origin = Payload.Origin;
	OutDeed.Instigator = Report.NamedDoer;
	OutDeed.Target = Payload.Target;
	OutDeed.Location = Payload.Location;
	OutDeed.Mask = Payload.Mask;
	OutDeed.Strength = Payload.Strength;
	OutDeed.Stance = Payload.Stance;
	OutDeed.TargetMass = Payload.TargetMass;
	OutDeed.ValuationUnitId = Payload.ValuationUnitId;
	OutDeed.Label = FString::Printf(TEXT("%s (by word)"), *Payload.Label);

	// Felt by its listener alone: left empty, it would be the deed's own participants.
	OutDeed.Recipients.Reset();
	FNarrativeRecipient& Listener = OutDeed.Recipients.AddDefaulted_GetRef();
	Listener.Id = Report.Target;
	Listener.Channel = ENarrativeChannel::Addressed;
	return true;
}

bool FNarrativeCampaign::IsKeptPastHorizon(const FNarrativeRoot& Root) const
{
	const FNarrativeRootPayload& Payload = Root.Payload;
	const bool bPartyDeed = IsPartyMember(Payload.Doer) || IsPartyMember(Payload.Instigator) || IsPartyMember(Payload.Target);
	if (bPartyDeed)
	{
		return true;
	}

	// A lie or an admission still remembered needs the deed it was about.
	for (const TPair<uint64, FNarrativeRoot>& Pair : Roots)
	{
		if (Pair.Value.Payload.AboutRoot == Root.RootId)
		{
			return true;
		}
	}

	return false;
}

void FNarrativeCampaign::ExpireRoot(int64 Tick, uint64 RootId)
{
	FNarrativeRoot* Root = Roots.Find(RootId);
	if (!Root)
	{
		return;
	}

	// Nothing is forgotten while word doesn't travel. Turned on again, word gives the deed a new horizon.
	if (!Word.bEnabled)
	{
		Root->HorizonTick = MAX_int64;
		return;
	}

	if (IsKeptPastHorizon(*Root))
	{
		// Never retold again, but looked at again later: what keeps it may be gone by then.
		FNarrativeScheduledWork Again;
		Again.Kind = ENarrativeWorkKind::ExpireRoot;
		Again.RootId = RootId;
		Again.DueTick = Tick + ToWaitTicks(Word.Horizon);
		Schedule(Again);
		return;
	}

	for (const FNarrativeAccount& Account : Root->Accounts)
	{
		TArray<uint64>* Held = RootsByHolder.Find(Account.Holder);
		if (Held)
		{
			Held->Remove(RootId);
		}
	}

	UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] Root %llu '%s' is forgotten."), Tick, RootId, *Root->Payload.Label);
	Roots.Remove(RootId);
	++Stats.RootsExpired;
}

void FNarrativeCampaign::RebuildWordIndex()
{
	TellsUnderWay.Reset();
	for (const TPair<int64, TArray<FNarrativeEvent>>& Pair : Ingress)
	{
		for (const FNarrativeEvent& Fact : Pair.Value)
		{
			if (Fact.Kind == ENarrativeEventKind::Report)
			{
				TellsUnderWay.Add(TPair<uint64, FNarrativeEntityId>(Fact.AboutRoot, Fact.Target));
			}
		}
	}

	TellsScheduled.Reset();
	for (const FNarrativeScheduledWork& Work : ScheduledWork)
	{
		if (Work.Kind == ENarrativeWorkKind::Tell)
		{
			TellsScheduled.Add(Work.Holder);
		}
	}
}

bool FNarrativeCampaign::TraceWord(const FNarrativeEntityId& Holder, uint64 RootId, TArray<FNarrativeReportRecord>& OutSteps) const
{
	OutSteps.Reset();
	const FNarrativeRoot* Root = Roots.Find(RootId);
	const FNarrativeAccount* Account = Root ? Root->FindAccount(Holder) : nullptr;
	if (!Account)
	{
		return false;
	}

	const bool bUnrecorded = Account->Source == ENarrativeAccountSource::Told && Account->ReportId == 0;
	if (bUnrecorded)
	{
		return false;
	}

	uint64 ReportId = Account->ReportId;
	while (ReportId != 0)
	{
		const FNarrativeReportRecord* Report = Root->FindReport(ReportId);
		if (!Report)
		{
			return false;
		}

		OutSteps.Insert(*Report, 0);
		ReportId = Report->ParentId;
	}

	return true;
}

FString FNarrativeCampaign::DescribeWord(const FNarrativeEntityId& Holder, uint64 RootId) const
{
	const FNarrativeRoot* Root = Roots.Find(RootId);
	if (!Root)
	{
		return FString::Printf(TEXT("root %llu isn't remembered"), RootId);
	}

	auto Name = [this](const FNarrativeEntityId& Id)
	{
		const FNarrativeEntityRecord* Record = Entities.Find(Id);
		return Record && !Record->DisplayName.IsEmpty() ? Record->DisplayName : Id.ToShortString();
	};

	const double At = NarrativeTime::ToSeconds(Root->Payload.OccurrenceTick);
	FString Text = FString::Printf(TEXT("root %llu '%s' at %s, %.1f s"), RootId, *Root->Payload.Label, *Root->Payload.Place.ToString(), At);

	TArray<FNarrativeReportRecord> Steps;
	const bool bComplete = TraceWord(Holder, RootId, Steps);
	for (const FNarrativeReportRecord& Step : Steps)
	{
		const double Sent = NarrativeTime::ToSeconds(Step.SentTick);
		const double Arrived = NarrativeTime::ToSeconds(Step.ArrivedTick);
		Text += FString::Printf(TEXT(" > %s told %s (%s to %s, %.1f to %.1f s, hop %d)"), *Name(Step.Teller), *Name(Step.Listener), *Step.FromPlace.ToString(), *Step.ToPlace.ToString(), Sent, Arrived, Step.Hops);
	}

	if (!bComplete)
	{
		Text += TEXT(" > (the rest isn't recorded)");
	}
	else if (Steps.IsEmpty())
	{
		Text += FString::Printf(TEXT(" > %s knows it first hand"), *Name(Holder));
	}

	return Text;
}
#pragma endregion
