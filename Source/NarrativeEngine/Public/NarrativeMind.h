#pragma once

#include "CoreMinimal.h"
#include "NarrativeIds.h"
#include "NarrativeMask.h"
#include "NarrativeStaticData.h"
#include "NarrativeVector.h"
#include "NarrativeMind.generated.h"

/** A mind's stance toward someone: the affinity after the Schmitt trigger (spec §6.2). */
UENUM(BlueprintType)
enum class ENarrativeStance : uint8
{
	None,
	Friendly,
	Hostile,
};

namespace NarrativeStance
{
	/* The trigger's states: -1 Hostile, 0 None, +1 Friendly. */
	inline int32 ToSign(ENarrativeStance Stance) { return Stance == ENarrativeStance::Hostile ? -1 : (Stance == ENarrativeStance::Friendly ? 1 : 0); }
	inline ENarrativeStance FromSign(int32 Sign) { return Sign < 0 ? ENarrativeStance::Hostile : (Sign > 0 ? ENarrativeStance::Friendly : ENarrativeStance::None); }
}

NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeStance Stance);

UENUM()
enum class ENarrativeLifeState : uint8
{
	Alive,
	Dead,
};

/**
 * A campaign entity (TDD §6 Entity): what the store knows of a character whether or not an actor
 * shows it. Positions are frozen at their authored values on the model presets (Pattern 24).
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeEntityRecord
{
	GENERATED_BODY()

	UPROPERTY()
	FNarrativeEntityId Id;

	/* The definition it was made from, as a full asset identity. */
	UPROPERTY()
	FSoftObjectPath TemplateId;

	UPROPERTY()
	FString DisplayName;

	UPROPERTY()
	FVectorND Position;

	UPROPERTY()
	FNarrativeMask Mask;

	UPROPERTY()
	float Mass = 1.f;

	/* Its archetype, and where that archetype is authored to sit. */
	UPROPERTY()
	FSoftObjectPath Archetype;

	UPROPERTY()
	FVectorND ArchetypeLocation;

	/* The factions it wears, as the game names them. Stacked identities sum their biases, then clamp. */
	UPROPERTY()
	TArray<FName> Factions;

	UPROPERTY()
	ENarrativeLifeState LifeState = ENarrativeLifeState::Alive;

	/* The region it was last seen in (FNarrativePlaceGraph). None: nowhere word can reach it. */
	UPROPERTY()
	FName Place;

	/* Minds relate only to individuals; objects and shared kinds stay on the faction tables. From the definition. */
	UPROPERTY()
	bool bIndividual = true;
};

/**
 * The warning before a social strike (TDD Pattern 17): a narrative record on game time, saved with
 * its relation. Harm through the stance waits until a warning has visibly completed since the turn.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeTell
{
	GENERATED_BODY()

	UPROPERTY()
	bool bActive = false;

	UPROPERTY()
	int64 StartTick = 0;

	/* The decision that turned Hostile. */
	UPROPERTY()
	int64 StartDecision = 0;

	UPROPERTY()
	bool bWarningSeen = false;

	UPROPERTY()
	int64 WarningSeenTick = 0;

	/* What moved the affinity across θH, for the Mind panel: the last valuation before the turn, or 0 for temper alone. */
	UPROPERTY()
	uint64 CauseEventId = 0;

	/*
	 * A betrayal's grace (TDD Pattern 20), for a tell toward a fellow party member. It starts once the warning has been
	 * seen, in the world (WarningSeen) or in the drawer of the conversation the turn happened in; only decisions after
	 * that count, and in a paused conversation only those on the beats of the party's own lines. The world warning
	 * (bWarningSeen) still gates harm on its own.
	 */
	UPROPERTY()
	bool bGraceStarted = false;

	UPROPERTY()
	int64 GraceStartTick = 0;

	/* Eligible decisions since the grace started that stayed Hostile. Removal commits when it reaches K. */
	UPROPERTY()
	int32 GraceDecisions = 0;

	/*
	 * Loaded with its world warning already seen, against a party member (TDD Pattern 21): the player of this session
	 * hasn't seen it, so it plays again in full and harm waits for it. The grace keeps its progress. Set by every load,
	 * so never saved and never hashed: a restored run reads the same truth as one that never stopped.
	 */
	bool bWarningReplayDue = false;

	/* Whether harm through this tell is released: its world warning seen, and not owed again after a load. */
	bool IsReleased() const { return bWarningSeen && !bWarningReplayDue; }

	/* This tell's identity, which a WarningSeen fact must name: a warning played for an earlier turn opens nothing. */
	uint64 GetIdentity() const { return bActive ? static_cast<uint64>(StartTick) + 1 : 0; }
};

/**
 * Why a mind must keep a relation however full it is (TDD Pattern 12): the subject is in its party, or
 * an active threat. The game sets these; they apply whether or not the relation exists yet.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativePin
{
	GENERATED_BODY()

	UPROPERTY()
	bool bParty = false;

	/* The tick the threat expires after; below zero for none. */
	UPROPERTY()
	int64 ThreatUntilTick = -1;

	bool IsActive(int64 Tick) const { return bParty || ThreatUntilTick >= Tick; }
};

/** What an affinity was made of, for the Mind panel (TDD Pattern 25). */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeAffinityParts
{
	GENERATED_BODY()

	/* a_pos: likeness to the sampled belief, on the observer's axes. */
	UPROPERTY()
	double Position = 0.0;

	/* tanh R. */
	UPROPERTY()
	double TanhRegard = 0.0;

	/* Own bias plus faction biases, clamped. */
	UPROPERTY()
	double Bias = 0.0;

	UPROPERTY()
	double PositionWeight = 0.0;

	UPROPERTY()
	double RegardWeight = 0.0;
};

/**
 * What one mind holds about one entity (spec §4.1; TDD Pattern 12): a diagonal Gaussian belief, the
 * regard ledger entry, the OU state and decision index, and the cached decision every consumer reads.
 * With learning on (P2) the belief moves with what the subject says; otherwise it stays at its first impression.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeRelation
{
	GENERATED_BODY()

	UPROPERTY()
	FNarrativeEntityId Subject;

	/* μ and diag Σ, as of BeliefTick: on the observer's axes, and on every axis something said has taught it about. */
	UPROPERTY()
	FVectorND Mean;

	UPROPERTY()
	FVectorND Variance;

	/* Where the belief started, so the Mind panel can show how far it has come. */
	UPROPERTY()
	FVectorND PriorMean;

	/* The tick Variance is aged to. */
	UPROPERTY()
	int64 BeliefTick = 0;

	/* Choices of the subject's this belief has learned from. */
	UPROPERTY()
	int32 Observations = 0;

	/* R as of RegardTick; decayed lazily. Clipped to ±Loyalty. */
	UPROPERTY()
	double Regard = 0.0;

	UPROPERTY()
	int64 RegardTick = 0;

	/* z, the OU state carrying the belief sample, as of NoiseTick, keyed by axis identity. */
	UPROPERTY()
	FVectorND Noise;

	UPROPERTY()
	int64 NoiseTick = 0;

	/* Keyed draw index of the last noise draw: 0 is the stationary draw at creation, k the k-th step. */
	UPROPERTY()
	int64 NoiseIndex = 0;

	/* Decisions taken; the next decision's number. */
	UPROPERTY()
	int64 DecisionCount = 0;

	/* The committed decision: affinity, stance, when, and a revision every decision bumps.
	 * Affinity is the spec and TDD's "reading" Ã (§6.1). The chain: deeds move Regard, Regard feeds Affinity, and
	 * Affinity through the Schmitt trigger is Stance. */
	UPROPERTY()
	double Affinity = 0.0;

	UPROPERTY()
	FNarrativeAffinityParts Parts;

	UPROPERTY()
	ENarrativeStance Stance = ENarrativeStance::None;

	UPROPERTY()
	int64 AsOfTick = 0;

	UPROPERTY()
	uint32 Revision = 0;

	/* False until the first decision; Affinity then holds the first impression's affinity, for care. */
	UPROPERTY()
	bool bDecided = false;

	UPROPERTY()
	FNarrativeTell Tell;

	UPROPERTY()
	int64 CreatedTick = 0;

	UPROPERTY()
	int64 LastTouchedTick = 0;

	UPROPERTY()
	int32 Flips = 0;
};

/** One valuation a mind applied, for the Mind panel's "why does A hate B?" (TDD Pattern 25). */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeValuationRecord
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 EventId = 0;

	UPROPERTY()
	uint64 ValuationUnitId = 0;

	UPROPERTY()
	int64 Tick = 0;

	UPROPERTY()
	FNarrativeEntityId Instigator;

	UPROPERTY()
	FNarrativeEntityId Target;

	UPROPERTY()
	FString Label;

	UPROPERTY()
	double Care = 0.0;

	UPROPERTY()
	double Approval = 0.0;

	UPROPERTY()
	double TargetMass = 1.0;

	/* ΔR before the batch's cap. */
	UPROPERTY()
	double RegardDelta = 0.0;

	/* Stored regard before and after the batch this valuation was summed into. */
	UPROPERTY()
	double RegardBefore = 0.0;

	UPROPERTY()
	double RegardAfter = 0.0;
};

/** What a mind expected of one thing someone said, before learning from it (TDD Patterns 14, 25). */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativePredictionRecord
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 EventId = 0;

	UPROPERTY()
	int64 Tick = 0;

	UPROPERTY()
	FNarrativeEntityId Actor;

	UPROPERTY()
	FString Label;

	/* The probability the mind gave it, its surprise S = -ln p, and the surprise it was to expect, H. */
	UPROPERTY()
	double Probability = 0.0;

	UPROPERTY()
	double Surprise = 0.0;

	UPROPERTY()
	double Entropy = 0.0;

	/* ω. 0: it was expected or not, and taught nothing. */
	UPROPERTY()
	double Weight = 0.0;

	/* No account of it: a mechanic, or a card with a private condition. */
	UPROPERTY()
	bool bUnknown = false;

	/* The update it was part of: the filter's stage, effective samples and calibration coverage. */
	UPROPERTY()
	int32 Stage = 0;

	UPROPERTY()
	double EffectiveSamples = 0.0;

	UPROPERTY()
	double Coverage = 1.0;

	/* ΔS = S - H. */
	double GetCenteredSurprise() const { return Surprise - Entropy; }
};

/** A mind (spec §4.1; TDD Pattern 12): one observer's sparse, subjective registry. */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeMind
{
	GENERATED_BODY()

	static constexpr int32 MaxValuationRecords = 20;

	/* |R| at or above this, decayed to now, is a live grudge or debt: forgotten after neutral relations. */
	static constexpr double LiveRegard = 0.05;

	UPROPERTY()
	FNarrativeEntityId Observer;

	/* Copied from the definition when the mind was made; editor tuning re-syncs it. */
	UPROPERTY()
	FNarrativeMindSheet Sheet;

	/* Where this mind believes each archetype sits (TDD Pattern 13). */
	UPROPERTY()
	TMap<FSoftObjectPath, FVectorND> ArchetypeBeliefs;

	UPROPERTY()
	TMap<FNarrativeEntityId, FNarrativeRelation> Relations;

	/* Promises and debts that must outlive capacity. Bounded and separate; empty until P2 gives it entries. */
	UPROPERTY()
	TArray<FNarrativeEntityId> Obligations;

	/* Party members and active threats, by subject: their relations are protected (TDD Pattern 12). */
	UPROPERTY()
	TMap<FNarrativeEntityId, FNarrativePin> Pins;

	/* Its decisions fall at Phase + k·Interval: a stable offset from its id, watched or not (TDD Pattern 18). */
	UPROPERTY()
	int64 PhaseTicks = 0;

	UPROPERTY()
	int64 IntervalTicks = 1000;

	UPROPERTY()
	int64 NextDecisionTick = 0;

	UPROPERTY()
	int64 LastCommittedTick = -1;

	/* Units already valued, so a duplicate completion never doubles a grievance. */
	UPROPERTY()
	TSet<uint64> ValuedUnits;

	/* The newest units kept whether or not anything could bring them back. */
	static constexpr int32 RecentUnits = 1024;

	/* ValuedUnits, oldest first: what FNarrativeCampaign::ForgetSpentUnits forgets by. */
	UPROPERTY()
	TArray<uint64> ValuedOrder;

	/* RecentUnits' worth of units the last sweep left: the next runs once there is another. */
	UPROPERTY()
	int32 ValuedSweeps = 0;

	/* The last valuations, newest last. */
	UPROPERTY()
	TArray<FNarrativeValuationRecord> RecentValuations;

	/* The last things said to or near it, and what it had expected, newest last. */
	UPROPERTY()
	TArray<FNarrativePredictionRecord> RecentPredictions;

	/* Chances to tell something taken so far: the index that keys the next one's draws (Pattern 23). */
	UPROPERTY()
	int64 TellIndex = 0;

	/* Optional relations refused because protected ones filled the budget: a capacity failure. */
	UPROPERTY()
	int32 CapacityFailures = 0;

	bool IsPinned(const FNarrativeEntityId& Subject, int64 Tick) const
	{
		const FNarrativePin* Pin = Pins.Find(Subject);
		return Pin && Pin->IsActive(Tick);
	}

	/**
	 * What capacity may never forget (TDD Pattern 12): a party member, an active threat, or a pending
	 * warning. A grudge is not protection; it only makes a relation the last of the unprotected to go.
	 */
	bool IsProtected(const FNarrativeRelation& Relation, int64 Tick) const
	{
		return Relation.Tell.bActive || IsPinned(Relation.Subject, Tick);
	}
};

/**
 * ReadRelation's answer (TDD §6): an immutable snapshot of the last decision. Reads never draw,
 * decide or advance time. A missing relation is explicit, never a silent fallback.
 */
struct NARRATIVEENGINE_API FNarrativeRelationSnapshot
{
	bool bMissing = true;
	int64 AsOfTick = 0;
	double Affinity = 0.0;
	ENarrativeStance Stance = ENarrativeStance::None;
	uint32 Revision = 0;
	bool bDecided = false;
	/* Regard decayed to the frontier, never the stored value of some earlier tick. */
	double Regard = 0.0;
	bool bTellActive = false;
	bool bWarningSeen = false;
};

/** Whether a mind would do something for someone. What to make of Undecided is the asker's: most take it for a no, a vendor for a yes. */
enum class ENarrativeWilling : uint8
{
	/* No mind, or it hasn't made up its mind about them. */
	Undecided,
	Unwilling,
	Willing,
};

/**
 * ReadWillingness's answer: a mind's committed affinity toward someone against one of its gates. Hostility isn't judged
 * here: a stance holds inside its band while the affinity moves on, so an asker it matters to reads Relation.Stance.
 */
struct NARRATIVEENGINE_API FNarrativeWillingness
{
	ENarrativeWilling Answer = ENarrativeWilling::Undecided;
	FNarrativeRelationSnapshot Relation;
	/* What was compared, Reading against Required. */
	double Reading = 0.0;
	double Required = 0.0;

	bool IsWilling() const { return Answer == ENarrativeWilling::Willing; }
	bool IsHostile() const { return Relation.Stance == ENarrativeStance::Hostile; }
};

/**
 * ForecastLine's answer: where a line would leave Observer's affinity toward its speaker. A forecast, not a promise:
 * the noise sample is held at the last decision, and the next decision draws on from it.
 */
struct NARRATIVEENGINE_API FNarrativeAffinityForecast
{
	bool bValid = false;
	/* Where things stand without the line, regard committed since the last decision included. What the line itself
	 * changes is the difference from these; the last committed affinity may be older than an earlier line. */
	double BaselineAffinity = 0.0;
	ENarrativeStance BaselineStance = ENarrativeStance::None;
	/* ΔR before the Loyalty cap. */
	double RegardDelta = 0.0;
	/* Regard after the line, capped: the first link of regard -> affinity -> stance. */
	double Regard = 0.0;
	double Affinity = 0.0;
	ENarrativeStance Stance = ENarrativeStance::None;
};
