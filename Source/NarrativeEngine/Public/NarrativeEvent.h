#pragma once

#include "CoreMinimal.h"
#include "NarrativeIds.h"
#include "NarrativeMask.h"
#include "NarrativeVector.h"
#include "NarrativeEvent.generated.h"

/** Who is responsible for an act (spec §3.3; TDD Pattern 15). Orders are providence and never acts. */
UENUM()
enum class ENarrativeOrigin : uint8
{
	Autonomous,
	/* What a character does under the player's order: its own deed, judged from the selected event alone. */
	PlayerDirected,
	/* No positional evidence by default; material harm still counts. */
	Forced,
};

/** How an act was chosen, which is what makes it evidence of where its actor stands (TDD Pattern 12). */
UENUM()
enum class ENarrativeSelection : uint8
{
	/* Not chosen by a rule an observer models: scripted, forced, an ability's own line. No positional evidence. */
	None,
	/* The character's own choice among everything it could say (NarrativeChoice::Reply). */
	Choice,
	/* Picked from the hand the Offer dealt: the player's words. */
	Offer,
};

/** Whether a blow was a sanctioned duel blow (FNarrativeDuel), as ruled by whoever saw it struck. */
UENUM()
enum class ENarrativeSanction : uint8
{
	/* No producer ruled: the campaign rules at commit, by the duel's window at OccurrenceTick. */
	Unruled,
	/* Struck inside a live duel between the two: valued at the duel scale. */
	Sanctioned,
	/* Struck outside one, even on a tick a duel covers: valued in full. */
	Unsanctioned,
};

/** What a fact records. Kinds past Death land with their increments. */
UENUM()
enum class ENarrativeEventKind : uint8
{
	/* A delivered line. */
	Line,
	/* An item that changed hands. */
	Gift,
	/* One attack's finalized harm to one target: its valuation unit. */
	Attack,
	/* An attack that completed without harm, perceived: the weaker attempt record. */
	AttackAttempt,
	Death,
	/* Two entities came within reach of each other's minds: relations form, nothing is valued. */
	Encounter,
	/* The warning before a social strike finished playing where it could be seen (TDD Pattern 17). */
	WarningSeen,
	/* An explicit Silence: the speaker chose to say nothing (D6). J = 0 always: it moves no regard, and it is the outcome P2 learns from. */
	Silence,
	/* A member left the party (TDD Pattern 20): its betrayal's one valuation unit, keyed by the tell it completes. Its
	 * meaning (ℓ, M, J) is authored content; until then J = 0 and it moves no one's regard. */
	Departure,
	/*
	 * A line's assertion of who did a deed (TDD B0-I), as the line's child: AboutRoot names the deed, NamedDoer or
	 * NamedGroup who is said to have done it (neither: no one). Reconciled against the listener's account as it commits.
	 * What it turned out to be may replace this kind: a caught lie commits as Deception, an accepted admission as Confession.
	 */
	Claim,
	/* A claim the listener knew to be false: done to the listener, h = -1, J from the card. */
	Deception,
	/* A claim that owned up to the deed, and wasn't doubted: the card's authored meaning. */
	Confession,
	/*
	 * Word of a deed reaching someone (Pattern 23): Instigator tells Target what they hold of AboutRoot, as they held it when
	 * it set out (SentTick). No deed itself: its listener values the deed it tells of, once, by the report's weight.
	 */
	Report,
	/* Instigator let Target live, who had submitted to them (TDD Pattern 16): h = +1. Finishing them is a Death. */
	Mercy,
	/* How a duel under a code came out: Instigator beat Target fairly (h = +1), or broke the code against it (h = -1). */
	DuelOutcome,
};

UENUM()
enum class ENarrativeOutcome : uint8
{
	Completed,
	/* Tried, and failed in a way others could see. */
	Attempted,
};

/** How a listener took a claim (TDD B0-I), from their own account of the deed alone. */
UENUM()
enum class ENarrativeClaimResult : uint8
{
	/* Not a claim, or one its listener couldn't weigh: no mind, or an unknown deed. */
	None,
	/* They saw who did it, and it wasn't who was claimed: their account stands. */
	Caught,
	/* It agrees with what they know: their account stands. */
	Confirmed,
	/* They didn't know, or were less sure than the claim makes them: their account now says what was claimed. */
	Believed,
	/* They were told otherwise by something they trust as much or more: their account stands. */
	Doubted,
	/* They hadn't heard of the deed: they hold an account of it now. */
	Told,
};

/** How a recipient perceived the act (TDD Pattern 11). Evidence weight scales beliefs (P4), never regard. */
UENUM()
enum class ENarrativeChannel : uint8
{
	Participant,
	Addressed,
	Overheard,
	Seen,
};

USTRUCT()
struct NARRATIVEENGINE_API FNarrativeRecipient
{
	GENERATED_BODY()

	UPROPERTY()
	FNarrativeEntityId Id;

	UPROPERTY()
	ENarrativeChannel Channel = ENarrativeChannel::Seen;

	/* Addressed 1, overheard 0.5 (candidate). */
	UPROPERTY()
	float EvidenceWeight = 1.f;

	/*
	 * Whether they saw who did it, not only what was done: a witness who saw only the wreck knows something happened
	 * but can't name the doer (TDD B0, an account's believed doer). True unless the producer knows otherwise.
	 */
	UPROPERTY()
	bool bPerceivedDoer = true;
};

/**
 * The record of one completed act (spec §3.3; TDD Pattern 11): immutable once committed, and valued
 * once per observer through its valuation unit. Producers stamp the occurrence tick and the snapshot
 * at completion; the store assigns identity and order.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeEvent
{
	GENERATED_BODY()

	static constexpr int32 SchemaVersion = 4;

	/* 4 (P2): Selection. A pending fact written earlier loads as None: it teaches no one anything. */
	/* 3 (B0): Hops, ToPlace, SentTick and Salience. */
	/* 2 (B0-G): AboutRoot, NamedDoer and NamedGroup. A pending fact written as 1 loads with none (it was about no deed). */
	/* The envelope layout this record was written in; the commit refuses any other (TDD §6). */
	UPROPERTY()
	int32 EnvelopeVersion = SchemaVersion;

#pragma region Identity
	/* (producer << 56) | producer sequence: the same inputs always get the same ids. */
	UPROPERTY()
	uint64 EventId = 0;

	/* The original deed a retelling descends from; its own id for a first-hand act. */
	UPROPERTY()
	uint64 RootId = 0;

	/* The act this one follows from, e.g. the attack behind a death. */
	UPROPERTY()
	uint64 ParentId = 0;

	/* The activation it completes: one delivered line, one swing. */
	UPROPERTY()
	uint64 ActivationId = 0;

	/* What is valued once per observer. Several events may share one (multi-hit, damage over time). */
	UPROPERTY()
	uint64 ValuationUnitId = 0;

	/*
	 * The producer's idempotency key for this completion: a report repeating one is the same event, and
	 * the store absorbs it at ingress. 0 derives it from (producer, kind, activation, instigator, target) when the
	 * fact names an activation; a fact with neither is always new.
	 */
	UPROPERTY()
	uint64 CompletionKey = 0;

	/* The horizon when the act completed. Deferred processing keeps it. */
	UPROPERTY()
	int64 OccurrenceTick = 0;

	UPROPERTY()
	uint8 Producer = 0;

	UPROPERTY()
	uint64 ProducerSequence = 0;

	/* Parents commit before children within one tick. */
	UPROPERTY()
	int32 CausalLayer = 0;
#pragma endregion

#pragma region Attribution
	/*
	 * Who did it and answers for it: the speaker, giver, attacker, killer. Never the perceiver (see
	 * Recipients). Non-deeds bend it: an unblamed Death names the victim; WarningSeen names the one warning.
	 */
	UPROPERTY()
	FNarrativeEntityId Instigator;

	/* The body that did it on the instigator's behalf: a summon, a projectile. Unset when they're one. */
	UPROPERTY()
	FNarrativeEntityId Causer;

	UPROPERTY()
	FNarrativeEntityId Target;

	/* What the act is about, when that isn't the target: the subject of a warning. */
	UPROPERTY()
	FNarrativeEntityId Subject;

	UPROPERTY()
	ENarrativeOrigin Origin = ENarrativeOrigin::Autonomous;

	UPROPERTY()
	ENarrativeEventKind Kind = ENarrativeEventKind::Line;

	UPROPERTY()
	ENarrativeOutcome Outcome = ENarrativeOutcome::Completed;

	UPROPERTY()
	ENarrativeSelection Selection = ENarrativeSelection::None;

	/*
	 * A blow's duel ruling, made when it was struck, so the world's answer to it (threat) and its valuation agree. A duel
	 * ends mid-tick, and a tick's window alone can't tell a blow before the yield from one after it.
	 */
	UPROPERTY()
	ENarrativeSanction Sanction = ENarrativeSanction::Unruled;
#pragma endregion

#pragma region About a deed
	/* The remembered deed (root) a line or a claim is about. 0: none. Neither its cause (ParentId) nor an entity (Subject). */
	UPROPERTY()
	uint64 AboutRoot = 0;

	/* Who the words say did it. Only what was said: never what the speaker privately believes. */
	UPROPERTY()
	FNarrativeEntityId NamedDoer;

	/* ... or the kind of them: an entity definition or a faction, by asset path ("the krugs"). Unset when NamedDoer is. */
	UPROPERTY()
	FSoftObjectPath NamedGroup;

	/*
	 * A claim's: its line's J, h and valuation unit, which it takes if it is accepted as an admission. Strength and Stance
	 * are what it is worth as a caught lie. Carried, because the line may have left the recent history by the time it commits.
	 */
	UPROPERTY()
	float LineStrength = 0.f;

	UPROPERTY()
	int32 LineStance = 0;

	UPROPERTY()
	uint64 LineValuationUnitId = 0;

	/* A report's: retellings from the deed, this one included; where it was headed (Place is where it set out); and when. */
	UPROPERTY()
	int32 Hops = 0;

	UPROPERTY()
	FName ToPlace;

	UPROPERTY()
	int64 SentTick = 0;

	/* ... and how much its teller had it to tell then: what they tell others meanwhile doesn't fade it on the way. */
	UPROPERTY()
	float Salience = 0.f;

	/* A claim's or a report's result, set as it commits. */
	UPROPERTY()
	ENarrativeClaimResult ClaimResult = ENarrativeClaimResult::None;
#pragma endregion

#pragma region Meaning
	/* The card or outcome policy, as a full asset identity. */
	UPROPERTY()
	FName DefinitionId;

	UPROPERTY()
	int32 DefinitionVersion = 0;

	/* ℓ, M and σ of what the act means. */
	UPROPERTY()
	FVectorND Location;

	UPROPERTY()
	FNarrativeMask Mask;

	UPROPERTY()
	float Sigma = 0.f;

	/* J: how hard it lands. 0 moves no one's regard. */
	UPROPERTY()
	float Strength = 0.f;

	/* h: +1 done to friends, -1 done to foes. */
	UPROPERTY()
	int32 Stance = 0;

	/* m_T, frozen at occurrence; 1 when there is no target. */
	UPROPERTY()
	float TargetMass = 1.f;
#pragma endregion

#pragma region Perception
	UPROPERTY()
	FName Place;

	/* Who perceived it. Empty means the participants alone. */
	UPROPERTY()
	TArray<FNarrativeRecipient> Recipients;
#pragma endregion

#pragma region Evidence
	/* For the Mind panel and trace. The private hand never enters an event. */
	UPROPERTY()
	FString Label;
#pragma endregion

	/* A deed moves regard; a meeting, a warning or a zero-strength line doesn't. */
	bool IsDeed() const;

	static uint64 MakeEventId(uint8 InProducer, uint64 Sequence) { return (static_cast<uint64>(InProducer) << 56) | (Sequence & 0x00FFFFFFFFFFFFFFull); }

	/* (producer, kind, activation, instigator, target): what makes two reports the same completion. */
	uint64 DeriveCompletionKey() const;

	/* One activation's valuation unit: kept apart from event ids by bit 55, so the two never collide. */
	static uint64 MakeActivationUnitId(uint8 InProducer, uint64 ActivationId) { return (static_cast<uint64>(InProducer) << 56) | (1ull << 55) | (ActivationId & 0x007FFFFFFFFFFFFFull); }
};

NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeEventKind Kind);
NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeOrigin Origin);
NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeClaimResult Result);
NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeChannel Channel);
