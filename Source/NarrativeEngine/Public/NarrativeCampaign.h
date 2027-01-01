#pragma once

#include "CoreMinimal.h"
#include "NarrativeCatalog.h"
#include "NarrativeChoice.h"
#include "NarrativeClock.h"
#include "NarrativeCommittedIds.h"
#include "NarrativeEvent.h"
#include "NarrativeIds.h"
#include "NarrativeMind.h"
#include "NarrativeParty.h"
#include "NarrativePlaces.h"
#include "NarrativeRoot.h"
#include "NarrativeSubmission.h"
#include "NarrativeWord.h"

class UNarrativeEntityDef;

NARRATIVEENGINE_API DECLARE_LOG_CATEGORY_EXTERN(LogNarrativeTrace, Log, All);

DECLARE_MULTICAST_DELEGATE_FiveParams(FOnNarrativeStanceDecided, const FNarrativeEntityId& /*Observer*/, const FNarrativeEntityId& /*Subject*/,
	ENarrativeStance /*Old*/, ENarrativeStance /*New*/, int64 /*Tick*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNarrativeTell, const FNarrativeEntityId& /*Observer*/, const FNarrativeEntityId& /*Subject*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnNarrativeEventCommitted, const FNarrativeEvent&);
/* The party record changed: a join (bJoined), a departure (with its reason), or a reorder or whole install (Member unset). */
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnNarrativePartyChanged, const FNarrativeEntityId& /*Member*/, bool /*bJoined*/, ENarrativeDepartureReason /*Reason*/);
/* A duel began (bStarted) or ended (its End says why). */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNarrativeDuelChanged, const FNarrativeDuel& /*Duel*/, bool /*bStarted*/);

/* Someone's choice was predicted, and learned from as far as it counts (TDD Pattern 14). Not sent for what the observer has no account of. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNarrativePrediction, const FNarrativeEntityId& /*Observer*/, const FNarrativePredictionRecord& /*Prediction*/);
/* Someone submitted (bBegan), or it is over (its End says how). */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNarrativeSubmissionChanged, const FNarrativeSubmission& /*Submission*/, bool /*bBegan*/);

/** Where FNarrativeCampaign::ReadBelief's answer came from. */
enum class ENarrativeBeliefSource : uint8
{
	/** Every axis from the relation. */
	Relation,
	/** The relation, with the axes it doesn't hold read as the first impression. */
	RelationAndFirstImpression,
	/** No relation yet: the first impression a meeting would form. */
	FirstImpression,
	/** Observer and subject are one: its own position. */
	Self,
};

NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeBeliefSource Source);

/** What a campaign is, so saves and telemetry can name it (TDD §6 CampaignHeader). */
struct NARRATIVEENGINE_API FNarrativeCampaignHeader
{
	static constexpr int32 ModelVersion = 1;
	static constexpr int32 SaveSchemaVersion = 1;

	uint64 Seed = 20260929;
	FString PresetId;
	uint32 StoreGeneration = 0;
	/* Runtime spawns allocate ids from here. */
	uint32 IdNamespace = 0;
	uint64 NextRuntimeId = 1;
	/* Activations (a delivered line, a swing, a gift) take ids from here, so they never repeat within the
	 * campaign however many worlds come and go: the dedup history lives exactly as long. */
	uint64 LastActivationId = 0;
	/* Bumped by every export: the game save stores it beside its actor half, and a load refuses a pair that disagrees. */
	uint64 CheckpointId = 0;
};

/** Counters the Mind panel and the determinism tests read. */
struct NARRATIVEENGINE_API FNarrativeCampaignStats
{
	/* A fact for a sealed tick: a producer defect. Shipping recovers; tests fail on any. */
	int32 LateFacts = 0;
	int32 DuplicateEvents = 0;
	int32 InvalidFacts = 0;
	/* A completion reported again with the same idempotency key: absorbed at ingress. */
	int32 DuplicateCompletions = 0;
	/* Recipients the store doesn't know: skipped, with a trace line each. */
	int32 UnknownRecipients = 0;
	/* Optional relations refused because the protected budget was exhausted, across all minds. */
	int32 CapacityFailures = 0;
	int64 CommittedEvents = 0;
	int64 Decisions = 0;
	int64 Valuations = 0;
	int64 DuplicateValuations = 0;
	/* Choices a mind predicted, beliefs updated, updates that needed the second stage, and ones kept out for bad numbers. */
	int64 Predictions = 0;
	int64 BeliefUpdates = 0;
	int64 SecondStages = 0;
	int32 FailedUpdates = 0;
	/* Conversation beats advanced (TDD Pattern 27), and beats refused because a producer still held a tick. */
	int64 Beats = 0;
	int64 HeldBeats = 0;
	/* Roots refused because the store held MaxRoots, and accounts refused because their holder held MaxRootsPerHolder. */
	int32 RefusedRoots = 0;
	int32 RefusedAccounts = 0;
	/* Word (Pattern 23): tellings that set out, held back a second by the rate, refused for want of room, and arrived after
	 * their root's horizon or to no one who could hear. */
	int64 TellsSent = 0;
	int64 TellsDelayed = 0;
	int64 TellsRefused = 0;
	int64 TellsStale = 0;
	int32 RootsExpired = 0;
};

/**
 * One speaker's dialog history toward one addressee (TDD Patterns 9, 10; §7 Relation): the opportunity counter that
 * keys every hand, Think, reply and bark, and the novelty memory of the last offers. Authoritative: saved with the
 * relation in P1, hashed now. A read or a hover never advances it.
 */
struct NARRATIVEENGINE_API FNarrativeDialogPairState
{
	/* More than any hand sheet's window W. */
	static constexpr int32 MaxRemembered = 8;

	uint64 Opportunities = 0;

	/* The families shown in each recent offer, oldest first. Mechanics and Silence never enter. */
	TArray<TArray<FName>> RecentOffers;

	/* Lines a history keeps: the most a requirement may look back. */
	static constexpr int32 MaxLineAffinities = 16;

	/*
	 * Read with the pair as (observer, subject): the observer's committed affinity toward the subject as each line between
	 * the two (either way, never Silence) committed, before the line was valued, oldest first. Lines before the observer's
	 * first decision about the subject leave no entry.
	 */
	TArray<double> LineAffinities;

	/* The once-per-addressee cards (UNarrativeDialogDef::bOncePerAddressee) the speaker has said to the addressee, by asset path. */
	TArray<FName> SpentCards;

	/*
	 * The speaker's latest line to the addressee (never Silence), as the addressee heard it: the deed it was about, and
	 * who it said did it (FNarrativeEvent::AboutRoot, NamedDoer). Accused Of Deed reads these (TDD B0-H).
	 */
	uint64 LastAboutRoot = 0;
	FNarrativeEntityId LastNamedDoer;

	/* Lines between the two, either way, from that line on, itself included. 0: the speaker has said nothing yet. */
	int32 LinesSinceLast = 0;
};

/**
 * One campaign's narrative truth (TDD Pattern 21): identities, minds, regard, the clock and the
 * ordered ingress. A plain object so tests run it headless; UNarrativeStoreSubsystem owns the
 * game's, with a game-instance lifetime. Actors, widgets and inspectors only read it.
 *
 * Commit procedure, per sealed tick (TDD §6): facts commit by causal layer, parents first, ordered
 * by (producer, sequence). Within a layer each observer-subject pair gathers its observations with
 * every care read frozen, sums its regard deltas, then caps once. After the last layer, the
 * decisions scheduled at that tick run and read them.
 */
class NARRATIVEENGINE_API FNarrativeCampaign
{
public:
	static constexpr uint64 DefaultSeed = 20260929;
	static constexpr int32 MaxRecentEvents = 64;
	/* Candidate budgets (TDD §9): past them new optional roots and accounts are refused, deterministically and logged. */
	static constexpr int32 DefaultRootBudget = 4096;
	static constexpr int32 DefaultRootsPerHolderBudget = 512;

	explicit FNarrativeCampaign(uint64 Seed = DefaultSeed);

	/** New game: everything forgotten, the clock at zero. */
	void Reset(uint64 Seed);

	const FNarrativeCampaignHeader& GetHeader() const { return Header; }
	void SetPresetId(const FString& InPresetId) { Header.PresetId = InPresetId; }
	const FNarrativeCampaignStats& GetStats() const { return Stats; }

#pragma region Entities
	/** A fresh id for a runtime spawn, from the campaign namespace and its counter. */
	FNarrativeEntityId AllocateRuntimeId();

	/** A fresh activation id: never repeats within this campaign, whichever world asks. */
	uint64 AllocateActivationId() { return ++Header.LastActivationId; }

	/**
	 * Registers an entity from its definition, and its mind if the sheet has one. An id already
	 * known keeps its state: that is a view rebinding after travel or streaming, not a new entity.
	 */
	FNarrativeEntityRecord* RegisterEntity(const FNarrativeEntityId& Id, const UNarrativeEntityDef& Def);

	/** The same from plain data, for tests and fixtures. A null Sheet, or one without a mind, makes none. */
	FNarrativeEntityRecord* RegisterEntity(const FNarrativeEntityRecord& Record, const FNarrativeMindSheet* Sheet);

	/** Editor tuning: every entity made from Def takes its authored sheet, mask, mass and position again. */
	void RefreshFromTemplate(const UNarrativeEntityDef& Def);

	const FNarrativeEntityRecord* FindEntity(const FNarrativeEntityId& Id) const { return Entities.Find(Id); }

	/** An entity minds may relate to. False for unknown ids. */
	bool IsIndividual(const FNarrativeEntityId& Id) const
	{
		const FNarrativeEntityRecord* Record = Entities.Find(Id);
		return Record && Record->bIndividual;
	}
	const TMap<FNarrativeEntityId, FNarrativeEntityRecord>& GetEntities() const { return Entities; }

	void SetFactions(const FNarrativeEntityId& Id, const TArray<FName>& Factions);

	/** b between two factions, as the game defines them. Unset pairs add nothing. */
	void SetFactionBias(FName ObserverFaction, FName SubjectFaction, double Bias);
	void ClearFactionBiases() { FactionBiases.Reset(); }
#pragma endregion

#pragma region Ingress
	/**
	 * Takes a producer's fact with its occurrence tick and snapshot, assigns its id and sequence, and
	 * enqueues it. An OccurrenceTick below zero means "now" (the horizon). A fact for a tick already
	 * committed is late: a producer defect, logged and moved to the next open tick.
	 *
	 * A completion reported again (same completion key) is the same event: nothing is enqueued and the
	 * first report's EventId comes back. So is a fact that arrives carrying an EventId already assigned.
	 */
	uint64 SubmitFact(FNarrativeEvent Fact, ENarrativeProducer Producer);

	/** Whether this completion key was already submitted, and its EventId if so. */
	uint64 FindCompletion(uint64 CompletionKey) const;

	/** How many activation completions a retry can always count on. Up to twice as many are held. */
	static constexpr int32 RecentCompletions = 4096;
	int32 GetCompletionCount() const { return Completions.Num(); }

	/** Game time passed: the world's dilated delta. */
	void Advance(double GameDeltaSeconds) { Clock.Advance(GameDeltaSeconds); }

	/**
	 * Commits whole sealed ticks, yielding once either work ticks or decisions reach the budget. A budget may delay work, never skip it:
	 * what's left stays as lag. Returns the decisions made. Listeners hear about stance changes, tells
	 * and committed events after the pump, never mid-commit.
	 */
	int32 Pump(int32 DecisionBudget = TNumericLimits<int32>::Max());

	FNarrativeClock& GetClock() { return Clock; }
	const FNarrativeClock& GetClock() const { return Clock; }

	/** Newest last. */
	const TArray<FNarrativeEvent>& GetRecentEvents() const { return RecentEvents; }
	int32 GetPendingFactCount() const;
#pragma endregion

#pragma region Reads
	/** The committed decision of Observer about Subject. Never draws, decides or advances time. */
	FNarrativeRelationSnapshot ReadRelation(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const;

	/**
	 * Whether Observer would do for Subject what Gate (a Gate.* tag) guards: its committed affinity plus Sway against the
	 * gate on its sheet, else DefaultGate, plus Resistance. Sway is what this asking adds, Resistance what stands against it.
	 */
	FNarrativeWillingness ReadWillingness(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, FName Gate, double DefaultGate, double Sway = 0.0, double Resistance = 0.0) const;

	bool HasMind(const FNarrativeEntityId& Observer) const { return Minds.Contains(Observer); }
	const FNarrativeMind* FindMind(const FNarrativeEntityId& Observer) const { return Minds.Find(Observer); }
	const TMap<FNarrativeEntityId, FNarrativeMind>& GetMinds() const { return Minds; }

	/** The choice rule's parameters as Speaker chooses: the defaults, with its mind's attentiveness as η. A speaker without a mind uses the defaults. */
	NarrativeChoice::FParams ChoiceParams(const FNarrativeEntityId& Speaker) const;
	const FNarrativeRelation* FindRelation(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const;

	/** R decayed to the frontier. */
	double GetRegardAtFrontier(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const;

	/**
	 * What Observer believes of Subject on Axes, in Axes order, for choosing what to say (TDD Pattern
	 * 10): the relation's μ and diag Σ where it holds the axis, else the first impression a meeting
	 * would form (§4.2). Never the subject's true position, and nothing is created or drawn. Talking
	 * to oneself reads one's own position, exactly. False when either entity is unknown.
	 */
	bool ReadBelief(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, const FNarrativeMask& Axes,
		TArray<double>& OutMean, TArray<double>& OutVariance, ENarrativeBeliefSource* OutSource = nullptr) const;

	/**
	 * What a line spoken to Observer by Speaker would do, by the commit's own rule (§8.5; care is 1 because Observer is
	 * its target), run through the last decision's affinity parts. Never draws, decides or advances time. Invalid
	 * without a relation.
	 */
	FNarrativeAffinityForecast ForecastLine(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Speaker, double Strength, int32 Stance,
		const FVectorND& Location, const FNarrativeMask& Mask) const;

	/**
	 * Observer's approval of an act about Location on Mask, by its own values on the axes both are about (-1..1): the
	 * term the commit weighs regard by. Unset when Observer has no mind. Never draws or advances time.
	 */
	TOptional<double> ReadApproval(const FNarrativeEntityId& Observer, const FVectorND& Location, const FNarrativeMask& Mask) const;

	/**
	 * ForecastLine's regard -> affinity -> stance chain for a regard change the caller valued itself: a player-facing
	 * preview values the line by what the speaker believes of Observer, never by Observer's true position as ForecastLine does.
	 */
	FNarrativeAffinityForecast ForecastRegardDelta(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Speaker, double RegardDelta) const;

	/**
	 * How many lines of strength J, each landing fully on Observer's values (ΔR = ±m J), move its affinity toward Speaker
	 * to Goal. Direction +1 ends at or above Goal; -1 ends strictly below it, as the Schmitt trigger's θH does. 0 when
	 * already there; INDEX_NONE only when regard saturates at the Loyalty cap short of it. An estimate for that J: a line
	 * off those values moves regard less (0.6 J), and a weaker or stronger card takes more or fewer lines.
	 */
	int32 CountLinesToAffinity(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Speaker, double Strength, int32 Direction, double Goal) const;

	/**
	 * Over every authoritative record in canonical order (TDD §7): header and counters, the frontier,
	 * producer sequences and holds, pending facts, committed and completed ids, entities, sheets,
	 * archetype beliefs, pins, relations with their tells, and every valued unit's identity. Inspection
	 * never changes it.
	 *
	 * Clock debt (horizon, remainder) is what differs between frame schedules that reach the same
	 * frontier, so it is left out unless asked for.
	 */
	uint32 ComputeStateHash(bool bIncludeClockDebt = false) const;
	/* Versioned domain checkpoint. Import validates a temporary campaign before replacing truth;
	 * view bindings and subscribers are owned outside this payload and remain intact. */
	bool ExportCheckpoint(TArray<uint8>& Bytes, uint64* OutCheckpointId = nullptr) const;
	/* ExpectedCheckpointId 0 accepts any (a save written before checkpoint ids). */
	bool ImportCheckpoint(const TArray<uint8>& Bytes, FString& Error, uint64 ExpectedCheckpointId = 0);
	bool IsCommitting() const
	{
		return bPumping;
	}
#pragma endregion

#pragma region Roots
	/**
	 * Whether a committed fact is remembered as a root (TDD B0, D13): a completed death, gift, departure, deception or
	 * confession, whatever its strength. Per-swing attacks aren't; their death is.
	 */
	static bool FormsRoot(const FNarrativeEvent& Fact);

	/** Every root, by its deed's event id. */
	const TMap<uint64, FNarrativeRoot>& GetRoots() const { return Roots; }
	const FNarrativeRoot* FindRoot(uint64 RootId) const { return Roots.Find(RootId); }

	/** The roots Holder has an account of, oldest first (formed tick, then id). Empty when none. Never creates anything. */
	TConstArrayView<uint64> GetHeldRoots(const FNarrativeEntityId& Holder) const;

	/**
	 * Holder comes upon what is left of Target: they learn of each remembered death of Target they hold no account of,
	 * as a witness who saw what was done but not who did it (no believed doer, Perceived, Overheard, at Confidence).
	 * Only a living mind learns, and only within its account budget (protected deeds past it). Never revises an
	 * account they already hold. Returns how many accounts it formed.
	 */
	int32 DiscoverAftermath(const FNarrativeEntityId& Holder, const FNarrativeEntityId& Target, float Confidence);

	/* Pattern 23's report weight: omega_r and gamma. */
	static constexpr double ReportWeight = 0.7;
	static constexpr double RetellingDecay = 0.8;

	/**
	 * omega_t: how sure Teller's word, Hops retellings from the deed, makes Listener. Trust before P2 is Listener's committed
	 * affinity toward Teller, mapped to 0-1 (D15, Candidate); a stranger's is 0.5.
	 */
	double ReadReportWeight(const FNarrativeEntityId& Listener, const FNarrativeEntityId& Teller, int32 Hops = 1) const;

	/**
	 * What Root was done to. A deception or a confession is about another deed, and what counts is that one's target: a lie
	 * about the cart is about the cart, though it was told to Rick.
	 */
	FNarrativeEntityId FindDeedTarget(const FNarrativeRoot& Root) const;

	/** Whether Entity is one of Group: made from that definition, or holding that faction. */
	bool IsOfGroup(const FNarrativeEntityId& Entity, const FSoftObjectPath& Group) const;

	/**
	 * How many roots the store keeps, and accounts each holder keeps, before refusing optional ones. A protected deed
	 * (by or to a party member, or by someone a witness is pinned to) is kept past either. Configuration, not truth.
	 */
	void SetRootBudgets(int32 InRootBudget, int32 InRootsPerHolderBudget)
	{
		RootBudget = FMath::Max(0, InRootBudget);
		RootsPerHolderBudget = FMath::Max(0, InRootsPerHolderBudget);
	}
#pragma endregion

#pragma region Places
	/** The authored graph, installed whole. Whoever was in a place it doesn't have is nowhere. Closed doors stay closed. */
	void SetPlaceGraph(const FNarrativePlaceGraph& InGraph);
	const FNarrativePlaceGraph& GetPlaceGraph() const { return PlaceGraph; }

	/** Id is in Place now. False when either is unknown; None is nowhere. */
	bool SetEntityPlace(const FNarrativeEntityId& Id, FName Place);

	/** Opens or closes every link through Door. Word already on its way arrives. */
	void SetDoorOpen(FName Door, bool bOpen);
	bool IsDoorOpen(FName Door) const { return !ClosedDoors.Contains(Door); }
#pragma endregion

#pragma region Word of deeds
	/** How word travels, and whether it does. Turning it on gives everyone with something to tell their chances to. */
	void SetWordSettings(const FNarrativeWordSettings& InSettings);
	const FNarrativeWordSettings& GetWordSettings() const { return Word; }

	/** Work owed at later ticks, soonest first. For inspectors and tests. */
	TArray<FNarrativeScheduledWork> GetScheduledWork() const;
	int32 GetTellsUnderWay() const { return TellsUnderWay.Num(); }

	/**
	 * How Holder came to know RootId: each telling, from the first witness to them. Empty when they know it first hand, or
	 * don't. False when a step is missing (told before records were kept).
	 */
	bool TraceWord(const FNarrativeEntityId& Holder, uint64 RootId, TArray<FNarrativeReportRecord>& OutSteps) const;

	/** TraceWord in words: the deed, who told whom, where and when. */
	FString DescribeWord(const FNarrativeEntityId& Holder, uint64 RootId) const;

	/** How much Holder has RootId to tell now. */
	double ReadSalience(const FNarrativeAccount& Account, int64 Tick) const;
#pragma endregion

#pragma region Dialog
	/** The pair's next opportunity index, advancing the counter: once per hand, Think, reply or bark (TDD Pattern 9). */
	uint64 TakeOpportunity(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee);

	/** The index the next TakeOpportunity returns. Never advances anything. */
	uint64 PeekOpportunity(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee) const;

	/** n_g: how many of the pair's last Window offers held Family (TDD Pattern 10). */
	int32 CountRecentOffers(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, FName Family, int32 Window) const;

	/**
	 * How far Observer's committed affinity toward Subject moved over the last Lines lines between the two (either way):
	 * now, minus where it stood before the earliest of them. Unset when fewer lines than that have passed since the
	 * observer first decided about the subject, or when Lines exceeds what a history keeps. Never draws or advances time.
	 */
	TOptional<double> ReadAffinityGain(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, int32 Lines) const;

	/**
	 * The deed Accuser's latest line to Accused blamed them for (TDD B0-H), when at most WithinLines lines have passed
	 * between the two since, that one included; 0 when there is none. What the accused heard, never what the accuser believes.
	 */
	uint64 FindAccusation(const FNarrativeEntityId& Accuser, const FNarrativeEntityId& Accused, int32 WithinLines) const;

	/** Speaker said Card, a once-per-addressee card, to Addressee: never again to them. Card is the card's asset path. */
	void MarkCardSpent(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, FName Card);

	/** Whether Speaker has said once-per-addressee Card to Addressee. Never creates anything. */
	bool IsCardSpent(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, FName Card) const;

	/** A hand was shown: its non-mechanic families enter the pair's novelty memory. A Think is a new offer and enters again. */
	void RecordOffer(const FNarrativeEntityId& Speaker, const FNarrativeEntityId& Addressee, const TArray<FName>& Families);

	const TMap<TTuple<FNarrativeEntityId, FNarrativeEntityId>, FNarrativeDialogPairState>& GetDialogPairs() const { return DialogPairs; }

	/**
	 * A conversation beat (TDD Pattern 27, D1): while a conversation holds the world paused, a committed line or reply
	 * advances narrative time by exactly Seconds (one decision interval) and seals it, so the addressee judges each line
	 * before it answers. False, advancing nothing, while any producer holds a tick; OutHeldBy names it.
	 */
	bool AdvanceBeat(double Seconds, FString* OutHeldBy = nullptr, const FNarrativeBeatContext* Beat = nullptr);
#pragma endregion

#pragma region Game hooks
	/** The party, as the roster now stands: each member with a mind keeps every other member pinned. */
	void SetPartyPins(const TArray<FNarrativeEntityId>& Members);
#pragma endregion

#pragma region Party
	/**
	 * The player's party by entity id (TDD Patterns 20, 21). Actors are views of it: EndPlay, streaming and loading only
	 * detach them, so none of those is a departure.
	 */
	const FNarrativePartyRecord& GetParty() const { return Party; }
	bool IsPartyMember(const FNarrativeEntityId& Id) const { return Id.IsValid() && Party.Members.Contains(Id); }
	bool AreCoMembers(const FNarrativeEntityId& A, const FNarrativeEntityId& B) const { return A != B && IsPartyMember(A) && IsPartyMember(B); }

	/** Member, PendingBetrayal (an active tell toward a fellow member), or NotMember. */
	ENarrativeMemberState GetMemberState(const FNarrativeEntityId& Id) const;

	/** The pending betrayal's tell, toward the member it is actually Hostile toward. Null unless PendingBetrayal. */
	const FNarrativeTell* FindPendingBetrayal(const FNarrativeEntityId& Id, FNarrativeEntityId* OutSubject = nullptr) const;

	/** A roster installed whole, as a load or the starting gather finds it: no join, no departure, no event; pins follow. */
	void InstallParty(const TArray<FNarrativeEntityId>& Members);

	/** A join the game committed (recruitment, a scripted join). Slot below zero appends. False if already a member. */
	bool JoinParty(const FNarrativeEntityId& Id, int32 Slot = INDEX_NONE);

	/** A departure the game committed (dismissal, death). Betrayal is the campaign's own decision; see the grace. */
	bool LeaveParty(const FNarrativeEntityId& Id, ENarrativeDepartureReason Reason);

	/** A reorder. False when Id is not a member or nothing moved. */
	bool MovePartyMember(const FNarrativeEntityId& Id, int32 Slot);

	/** K: Hostile decisions after the seen warning before a betrayal removes the member (TDD Pattern 20; K=1 Candidate). */
	void SetBetrayalGrace(int32 K) { BetrayalGrace = FMath::Max(1, K); }
	int32 GetBetrayalGrace() const { return BetrayalGrace; }

	/** Whether a grace runs and a betrayal can commit at all: the game turns it on with its Party feature (P1), so earlier
	 * presets keep their baseline. Off by default. */
	void SetDeparturesEnabled(bool bEnabled) { bDeparturesEnabled = bEnabled; }
	bool AreDeparturesEnabled() const { return bDeparturesEnabled; }

	/** J of a betrayal's Departure deed (h = -1, the betrayed's mass scales it): what the betrayed and the rest of the party
	 * hold against the betrayer. */
	void SetBetrayalStrength(float J) { BetrayalStrength = FMath::Max(0.f, J); }

	/** The player's own character: never departs by betrayal or death. Invalid clears it. */
	void SetPartyPlayerCharacter(const FNarrativeEntityId& Id);

	/** Who perceived a deed the campaign itself commits (a betrayal): the game's perception rules append witnesses to the
	 * fact's recipients. Unset, only the participants value it. Configuration, kept across Reset and loads. */
	void SetWitnessResolver(TFunction<void(FNarrativeEvent&)> Resolver) { WitnessResolver = MoveTemp(Resolver); }

	/** See FNarrativePartyRecord::bProvisional. */
	void SetPartyProvisional(bool bProvisional) { Party.bProvisional = bProvisional; }
#pragma endregion

#pragma region Duels
	/**
	 * Sanctioned combat between two members (see FNarrativeDuel): begins now, at the horizon. False when they aren't both
	 * living members or either is already fighting one. Asking whether they would is the game's (willingness, standing).
	 * CodePath identifies the rules allowing a duel outside the party.
	 */
	bool StartDuel(const FNarrativeEntityId& Challenger, const FNarrativeEntityId& Challenged, const FString& CodePath = FString());

	/** Ends the duel Participant is fighting, through the tick in progress. Loser names who lost it, for Downed, Yielded and Broken. */
	bool EndDuel(const FNarrativeEntityId& Participant, ENarrativeDuelEnd Reason, const FNarrativeEntityId& Loser = FNarrativeEntityId());

	/** The duel Participant is fighting now, or null. */
	const FNarrativeDuel* FindDuel(const FNarrativeEntityId& Participant) const;

	/** Whether A and B are fighting each other now. */
	bool AreDueling(const FNarrativeEntityId& A, const FNarrativeEntityId& B) const;

	/** Whether a blow between A and B struck at Tick fell inside a duel between them, fought or since ended. */
	bool IsSanctioned(const FNarrativeEntityId& A, const FNarrativeEntityId& B, int64 Tick) const;

	/** How much a sanctioned blow moves regard, against an unsanctioned one: 0 (the default) moves none. Configuration. */
	void SetDuelHarmScale(float Scale) { DuelHarmScale = FMath::Max(0.f, Scale); }
	float GetDuelHarmScale() const { return DuelHarmScale; }
#pragma endregion

#pragma region Learning
	/** What characters may say, by what anyone knows: the menu a listener weighs each line against. */
	void SetChoiceCatalog(const FNarrativeChoiceCatalog& InCatalog);

	void SetLearningSettings(const FNarrativeLearningSettings& InSettings) { Learning = InSettings; }
	const FNarrativeLearningSettings& GetLearningSettings() const { return Learning; }

	/** The axes anything in the catalog is about, in the order beliefs are updated on. */
	const FNarrativeMask& GetCatalogAxes() const { return CatalogAxes; }

	/**
	 * What Observer supposes Actor chose from when it spoke to Addressee: the cards its kind may say, and what they would
	 * be worth to an actor who sees Addressee as a first meeting would. OutCards names each wording. False without one.
	 */
	bool SupposeOpportunity(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Actor, const FNarrativeEntityId& Addressee,
		NarrativeLearning::FOpportunity& OutOpportunity, TArray<FName>& OutCards) const;
#pragma endregion

#pragma region Submission
	/**
	 * Loser, beaten by Victor, gives up the fight (TDD Pattern 16). False when either is unknown or dead, they are one, or
	 * Loser has submitted already.
	 */
	bool Submit(const FNarrativeEntityId& Loser, const FNarrativeEntityId& Victor);

	/** It is over, one way or another; a mercy stays on record until it is broken. False when Loser hadn't submitted. */
	bool EndSubmission(const FNarrativeEntityId& Loser, ENarrativeSubmissionEnd End);

	/** Loser's submission, or null when it is on no one's mercy. */
	const FNarrativeSubmission* FindSubmission(const FNarrativeEntityId& Loser) const;

	/** Whether a mercy stands between the two: one spared the other, or a fellow party member of theirs did. */
	bool IsMercyBetween(const FNarrativeEntityId& A, const FNarrativeEntityId& B) const;

	/** The latest mercy standing between the two, or null. */
	const FNarrativeSubmission* FindMercy(const FNarrativeEntityId& A, const FNarrativeEntityId& B) const;

	/** One of the two struck the other again: no mercy between them protects anyone any more. */
	void BreakMercyBetween(const FNarrativeEntityId& A, const FNarrativeEntityId& B);
	const TMap<FNarrativeEntityId, FNarrativeSubmission>& GetSubmissions() const { return Submissions; }
	const TArray<FNarrativeSubmission>& GetMercies() const { return Mercies; }
#pragma endregion

#pragma region Game hooks (threat)
	/** Source threatens Observer until UntilTick: pinned so long. Every new threat fact extends it. */
	void PinThreat(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Source, int64 UntilTick);
	void UnpinThreat(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Source);
#pragma endregion

#pragma region Fixtures
	/**
	 * A fixture's acquaintance (gyms and tests only): Observer believes Subject is at N(Mean, Spread² I)
	 * from now on. Makes the relation if needed. The noise state is kept; nothing is redrawn.
	 */
	bool FixtureSetBelief(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, const FVectorND& Mean, double Spread);

	/** A fixture's meeting at the next open tick, without waiting for perception. */
	bool FixtureMeet(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject);

	/**
	 * A fixture's sheet (gyms and tests only): Id's mind runs Sheet from now on, made if it had none,
	 * and its mask becomes Mask when given. The asset is untouched; tuning still belongs there.
	 */
	bool FixtureSetSheet(const FNarrativeEntityId& Id, const FNarrativeMindSheet& Sheet, const FNarrativeMask* Mask = nullptr);

	/** A fixture's history (tests only): Observer's stored regard for Subject is R as of the next open tick. */
	bool FixtureSetRegard(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, double R);
#pragma endregion

	FOnNarrativeStanceDecided OnStanceDecided;
	FOnNarrativeTell OnTellStarted;
	/* The turn reversed before its warning was seen: any pending strike is off. */
	FOnNarrativeTell OnTellCancelled;
	FOnNarrativeTell OnWarningSeen;
	FOnNarrativeEventCommitted OnEventCommitted;
	FOnNarrativePartyChanged OnPartyChanged;
	FOnNarrativeDuelChanged OnDuelChanged;
	FOnNarrativePrediction OnPrediction;
	FOnNarrativeSubmissionChanged OnSubmissionChanged;

private:
	void SerializeCheckpoint(FArchive& Archive);
	FNarrativeMind& AddMind(const FNarrativeEntityId& Observer, const FNarrativeMindSheet& Sheet);
	void ScheduleFirstDecision(FNarrativeMind& Mind) const;

	void CommitTick(int64 Tick, int32& InOutDecisions);
	void CommitLayer(int64 Tick, TArrayView<FNarrativeEvent> Facts);
	void ApplyWorldConsequences(int64 Tick, const FNarrativeEvent& Fact);

	/* One choice as one observer saw it, waiting for the layer's other evidence about the same actor. */
	struct FObservedChoice
	{
		NarrativeLearning::FOpportunity Opportunity;
		int32 Outcome = 0;
		double Weight = 1.0;
		double Lapse = 0.02;
		bool bOffered = false;
		uint64 EventId = 0;
		FString Label;
	};
	struct FBeliefBatch
	{
		FNarrativeEntityId Observer;
		FNarrativeEntityId Actor;
		TArray<FObservedChoice> Choices;
	};
	/** Adds what each perceiver of Fact can tell about its actor from it. Nothing when it wasn't chosen by a rule they model. */
	void GatherEvidence(int64 Tick, const FNarrativeEvent& Fact, TArray<FBeliefBatch>& Batches);
	/** Everything one observer saw of one actor in this layer, as one update of the belief it held before any of it. */
	void ApplyEvidence(int64 Tick, const FBeliefBatch& Batch);
	/** Brings Relation's variance to Tick: an old belief grows less sure, up to a first impression's spread. */
	void AgeBelief(const FNarrativeMind& Mind, FNarrativeRelation& Relation, int64 Tick) const;
	/** What meeting Subject would make Observer believe of it on Axes (§4.2). False when either is unknown. Nothing is created. */
	bool ReadFirstImpression(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject, const FNarrativeMask& Axes,
		TArray<double>& OutMean, TArray<double>& OutVariance) const;
	/** Remembers Fact as a root, with an account for each living mind that took part in it or perceived it. */
	void FormRoot(int64 Tick, const FNarrativeEvent& Fact);
	/**
	 * Weighs a claim against its listener's own account (TDD B0-I, D16) before it commits, and makes Claim what it turned
	 * out to be: a caught lie a Deception, an accepted admission a Confession, anything else no deed. Never reads the truth.
	 * OutWeight is what the speaker's word is worth to the listener.
	 */
	void ReconcileClaim(int64 Tick, FNarrativeEvent& Claim, double& OutWeight);
	/** A report arrives: its listener's account is formed, confirmed, revised or stands. OutWeight is what the word is worth to them. */
	void ReconcileReport(int64 Tick, FNarrativeEvent& Report, double& OutWeight);
	/**
	 * Listener's account of Root against Said, which they can hear: formed, made surer, revised or left. A
	 * disagreement with what they saw is Caught. Never reads the truth.
	 */
	ENarrativeClaimResult WeighWord(int64 Tick, const FNarrativeMind& Listener, FNarrativeRoot& Root, const FNarrativeTestimony& Said);
	/** The deed Said, a report or a claim, tells of, as its listener values it: done by whom they were told. False when it moves them no further. */
	bool MakeRetoldDeed(const FNarrativeEvent& Said, FNarrativeEvent& OutDeed) const;
	/** Forgets the valued units nothing can bring back, but for the newest. */
	void ForgetSpentUnits(FNarrativeMind& Mind) const;

	/** Everything due at Tick. */
	void RunScheduledWork(int64 Tick);
	void Schedule(const FNarrativeScheduledWork& Work);
	/** Holder has a chance to pass something on at Tick, and is given its next one while it has anything to tell. */
	void TakeTellChance(int64 Tick, const FNarrativeEntityId& Holder);
	/** Whether as much word as may set out in the game second Second has. */
	bool IsTellRateSpent(int64 Second) const;
	/** Teller tells someone in reach of Root if the draw Whether falls to it, Whom picking the listener. False: another story may be told instead. */
	bool TellStory(int64 Tick, const FNarrativeEntityId& Teller, FNarrativeRoot& Root, double Salience, double Whether, double Whom);
	void ScheduleChance(const FNarrativeEntityId& Holder, int64 DueTick);
	/** Holder's next chance after Tick, unless one is scheduled or it has nothing to tell. */
	void ScheduleTell(const FNarrativeEntityId& Holder, int64 Tick);
	/** A chance for everyone with something to tell and none scheduled, and a horizon for every root without one. */
	void ScheduleMissingWork();
	/** Root is retold until the horizon from Tick on, and expires after it. Nothing while word doesn't travel. */
	void SetHorizon(FNarrativeRoot& Root, int64 Tick);
	/** Teller's word of Root, which has Salience to them, sets out for Listener. */
	void SendWord(int64 Tick, const FNarrativeEntityId& Teller, const FNarrativeRoot& Root, const FNarrativeAccount& Account, double Salience, const FNarrativeEntityId& Listener, int64 TravelTicks);
	/** A living mind, not the player's own character: that one speaks only when the player says so. */
	bool CanTell(const FNarrativeEntityId& Holder) const;
	/** Whether Holder still has RootId to tell at Tick, and how much. */
	bool IsNews(const FNarrativeEntityId& Holder, uint64 RootId, int64 Tick, double& OutSalience) const;
	/** Everything Holder has to tell at Tick with its salience, what matters most first. */
	void GatherNews(const FNarrativeEntityId& Holder, int64 Tick, TArray<TPair<uint64, double>>& OutNews) const;
	/** Those Teller may meet from where it is, and could tell Root to, by id, with the ticks word takes to each. */
	void GatherListeners(const FNarrativeEntityId& Teller, const FNarrativeRoot& Root, TArray<TPair<FNarrativeEntityId, int64>>& OutListeners) const;
	/** How much whoever perceived Root has it to tell. */
	double DeedSalience(const FNarrativeRoot& Root) const;
	/** Account, already on its root, is news to its holder from Tick on: how much they have it to tell, and a chance to. */
	void GiveNews(FNarrativeAccount& Account, double Salience, int64 Tick);
	void ExpireRoot(int64 Tick, uint64 RootId);
	/** Whether Root outlives its horizon: the party's own history, or what a kept root is about. */
	bool IsKeptPastHorizon(const FNarrativeRoot& Root) const;
	/** TellsUnderWay and TellsScheduled from what was loaded. */
	void RebuildWordIndex();

	/** Whether Account already says what Said does. A denial agrees with any account that doesn't blame the one denying. */
	bool DoesAccountAgree(const FNarrativeAccount& Account, const FNarrativeTestimony& Said) const;
	/** Account now says what Said does, as sure as it was worth; what it said before is kept as superseded. */
	static void ReviseAccount(FNarrativeAccount& Account, const FNarrativeTestimony& Said);
	/** Puts Account in Root, by holder, and in its holder's index. */
	FNarrativeAccount& AddAccount(FNarrativeRoot& Root, FNarrativeAccount&& Account);
	/** A line committed: the pair remembers what it was about, and both directions count it. */
	void RecordSaidLine(const FNarrativeEvent& Line);
	/** Adds Candidate to Knowers unless they are unset or listed already. */
	static void AddKnower(TArray<FNarrativeRecipient, TInlineAllocator<8>>& Knowers, const FNarrativeRecipient& Candidate);
	/** Whether Fact is kept past the store's root budget: by or to a party member, or by someone a witness is pinned to. */
	bool IsProtectedDeed(const FNarrativeEvent& Fact, int64 Tick) const;
	/** Whether Mind keeps an account of a deed past its own budget: done to them, or by or to someone they are pinned to. */
	bool IsProtectedFor(const FNarrativeMind& Mind, const FNarrativeEntityId& Instigator, const FNarrativeEntityId& Target, int64 Tick) const;
	/** Whether Holder may keep one more account of a deed: under their budget, or the deed is protected for them. */
	bool HasAccountRoom(const FNarrativeMind& Mind, const FNarrativeEntityId& Instigator, const FNarrativeEntityId& Target, int64 Tick) const;
	/** Adds RootId to Holder's index, keeping it oldest first. */
	void IndexHeldRoot(const FNarrativeEntityId& Holder, uint64 RootId);
	/** Whether Root goes before the root OtherId in a holder's index: formed earlier, or in the same tick with a lower id. */
	bool IsHeldBefore(const FNarrativeRoot& Root, uint64 OtherId) const;
	/** RootsByHolder from Roots: after a load. */
	void RebuildRootIndex();
	/** A line between Observer and Subject committed: Observer's committed affinity toward Subject enters the pair's history. */
	void RecordLineAffinity(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject);
	void RunDecisions(int64 Tick, int32& InOutDecisions);
	void Decide(FNarrativeMind& Mind, FNarrativeRelation& Relation, int64 Tick);

	/**
	 * The relation, made now from a first impression if this is the meeting. Null when refused.
	 *
	 * Capacity (TDD Pattern 12): a full registry forgets the unprotected relation that matters least, a
	 * neutral one before a grudge and the least recently touched among equals, never one the commit in
	 * progress has reserved. An optional relation (a meeting) is refused once protected relations fill
	 * their budget; a required one (a deed's witness, a pin) never is while anything can be forgotten.
	 */
	FNarrativeRelation* EnsureRelation(FNarrativeMind& Mind, const FNarrativeEntityId& Subject, int64 Tick,
									   bool bRequired = true);
	const FVectorND& GetArchetypeBelief(FNarrativeMind& Mind, const FNarrativeEntityRecord& Subject);
	void AdvanceNoise(const FNarrativeMind& Mind, FNarrativeRelation& Relation, int64 Tick) const;
	double ComputeAffinity(const FNarrativeMind& Mind, const FNarrativeRelation& Relation, double RegardNow,
						   FNarrativeAffinityParts& OutParts) const;
	double GetFactionBias(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Subject) const;
	double ApprovalOf(const FNarrativeMind& Mind, const FNarrativeEvent& Fact) const;

	void FlushNotifications();

	/* The grace's bookkeeping for one decision about a fellow member; true when the betrayal must now commit. */
	bool AdvanceGrace(const FNarrativeMind& Mind, FNarrativeRelation& Relation, ENarrativeStance Old, ENarrativeStance New, int64 Tick) const;
	/* Removes Member and emits its betrayal's one Departure fact, keyed by the tell it completes. */
	void CommitBetrayal(const FNarrativeEntityId& Member, const FNarrativeEntityId& Subject, const FNarrativeTell& Tell, int64 Tick);
	/* Party records changed: pins follow, the revision bumps, listeners hear after the pump. */
	void NoteParty(const FNarrativeEntityId& Member, bool bJoined, ENarrativeDepartureReason Reason);
	/* Drops ended duels whose every covered tick has committed. */
	void PruneDuels(int64 CommittedTick);

	FNarrativeCampaignHeader Header;
	FNarrativeCampaignStats Stats;
	FNarrativeClock Clock;

	TMap<FNarrativeEntityId, FNarrativeEntityRecord> Entities;
	TMap<FNarrativeEntityId, FNarrativeMind> Minds;
	TMap<TPair<FName, FName>, double> FactionBiases;

	/* Facts waiting for their tick to seal, by occurrence tick. */
	TMap<int64, TArray<FNarrativeEvent>> Ingress;
	FNarrativeCommittedIds CommittedEventIds;
	/* Every completion key submitted, with the EventId it got: the once-only ledger for events. */
	TMap<uint64, uint64> Completions;
	/* The completion keys derived from an activation, oldest first. Ids never repeat, so one this far back has no retry left. */
	TArray<uint64> CompletionOrder;

	/* Relations a commit in progress has touched, as (observer, subject): eviction never takes them mid-batch. */
	TSet<TPair<FNarrativeEntityId, FNarrativeEntityId>> Reserved;
	TArray<FNarrativeEvent> RecentEvents;

	struct FStanceNotice
	{
		FNarrativeEntityId Observer;
		FNarrativeEntityId Subject;
		ENarrativeStance Old;
		ENarrativeStance New;
		int64 Tick;
	};
	struct FTellNotice
	{
		enum class EKind : uint8 { Started, Cancelled, Seen } Kind;
		FNarrativeEntityId Observer;
		FNarrativeEntityId Subject;
	};
	TArray<FStanceNotice> StanceNotices;
	TArray<FTellNotice> TellNotices;
	TArray<FNarrativeEvent> CommittedNotices;
	struct FPartyNotice
	{
		FNarrativeEntityId Member;
		bool bJoined = false;
		ENarrativeDepartureReason Reason = ENarrativeDepartureReason::Dismissed;
	};
	TArray<FPartyNotice> PartyNotices;
	struct FDuelNotice
	{
		FNarrativeDuel Duel;
		bool bStarted = false;
	};
	TArray<FDuelNotice> DuelNotices;
	struct FPredictionNotice
	{
		FNarrativeEntityId Observer;
		FNarrativePredictionRecord Prediction;
	};
	TArray<FPredictionNotice> PredictionNotices;
	struct FSubmissionNotice
	{
		FNarrativeSubmission Submission;
		bool bBegan = false;
	};
	TArray<FSubmissionNotice> SubmissionNotices;

	/* Mercy joins A and B: one spared the other, or a fellow party member of theirs did. */
	bool Protects(const FNarrativeSubmission& Mercy, const FNarrativeEntityId& A, const FNarrativeEntityId& B) const;
	bool bPumping = false;

	FNarrativePartyRecord Party;
	/* Configuration, not truth: the game sets it from db.Narrative.BetrayalGrace. */
	int32 BetrayalGrace = 1;
	bool bDeparturesEnabled = false;
	float BetrayalStrength = 0.6f;
	TFunction<void(FNarrativeEvent&)> WitnessResolver;
	/* Configuration, not truth: the game sets it from db.Narrative.Duel.HarmScale. */
	float DuelHarmScale = 0.f;
	/* Configuration, not truth (SetChoiceCatalog, SetLearningSettings). CatalogSlots places each card's mask in CatalogAxes. */
	FNarrativeChoiceCatalog Catalog;
	FNarrativeMask CatalogAxes;
	TArray<TArray<int32>> CatalogSlots;
	TArray<TArray<double>> CatalogLocations;
	FNarrativeLearningSettings Learning;

	/* Who has given up a fight, by who. Saved and hashed. */
	TMap<FNarrativeEntityId, FNarrativeSubmission> Submissions;
	/* Submissions that ended in mercy, oldest first, one per loser and victor. Whoever was spared may submit to someone
	 * else, and that ends none of these. Saved and hashed. */
	TArray<FNarrativeSubmission> Mercies;

	/* The paused-conversation beat being committed, if any (AdvanceBeat). */
	const FNarrativeBeatContext* CurrentBeat = nullptr;

	TMap<TTuple<FNarrativeEntityId, FNarrativeEntityId>, FNarrativeDialogPairState> DialogPairs;

	/* Remembered deeds (TDD §7 Root), by event id: authoritative, saved and hashed. */
	TMap<uint64, FNarrativeRoot> Roots;
	/* Derived from Roots, never saved: each holder's root ids, oldest first, so a legality check reads only its speaker's. */
	TMap<FNarrativeEntityId, TArray<uint64>> RootsByHolder;
	/* Configuration, not truth (SetRootBudgets). */
	int32 RootBudget = DefaultRootBudget;
	int32 RootsPerHolderBudget = DefaultRootsPerHolderBudget;

	/* Places (Pattern 22): the authored graph as installed, and which doors are shut. Saved and hashed. */
	FNarrativePlaceGraph PlaceGraph;
	TSet<FName> ClosedDoors;

	/* Work owed later, a heap by FNarrativeScheduledWork's order. Saved and hashed. */
	TArray<FNarrativeScheduledWork> ScheduledWork;
	/* Tellings that set out in the game second TellSecond, against the rate. Saved and hashed: it decides who waits. */
	int64 TellSecond = -1;
	int32 TellsThisSecond = 0;
	/* Derived: (root, listener) with word under way, one at a time, and holders with a chance scheduled. */
	TSet<TPair<uint64, FNarrativeEntityId>> TellsUnderWay;
	TSet<FNarrativeEntityId> TellsScheduled;
	/* Configuration, not truth (SetWordSettings). */
	FNarrativeWordSettings Word;
};
