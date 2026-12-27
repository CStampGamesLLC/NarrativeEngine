#pragma once

#include "Algo/BinarySearch.h"
#include "CoreMinimal.h"
#include "NarrativeEvent.h"
#include "NarrativeIds.h"
#include "NarrativeRoot.generated.h"

/** How a holder came to know a root (TDD Pattern 23). */
UENUM()
enum class ENarrativeAccountSource : uint8
{
	/* Took part in it, or saw it. */
	Perceived,
	/* Heard it from a teller. */
	Told,
};

/**
 * One holder's version of a root (TDD §7 Root holders): who they believe did it, how sure they are, and where that came
 * from. The root is the truth and never changes; an account is what a claim can revise.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeAccount
{
	GENERATED_BODY()

	UPROPERTY()
	FNarrativeEntityId Holder;

	/* Who they believe did it. Unset with BelievedGroup unset too: no one did, or they don't know who. */
	UPROPERTY()
	FNarrativeEntityId BelievedDoer;

	/* ... or only what kind did it, as they were told: an entity definition or a faction, by asset path ("the krugs"). */
	UPROPERTY()
	FSoftObjectPath BelievedGroup;

	/* 0-1: the channel's evidence weight when perceived; the report's weight when told. */
	UPROPERTY()
	float Confidence = 0.f;

	UPROPERTY()
	ENarrativeAccountSource Source = ENarrativeAccountSource::Perceived;

	/* How they perceived it, when they did. */
	UPROPERTY()
	ENarrativeChannel Channel = ENarrativeChannel::Seen;

	/* Who told them. Unset when perceived. */
	UPROPERTY()
	FNarrativeEntityId Teller;

	/* Retellings between the deed and this holder: 0 when perceived. */
	UPROPERTY()
	int32 Hops = 0;

	UPROPERTY()
	int64 LearnedTick = 0;

	UPROPERTY()
	int64 RevisedTick = 0;

	UPROPERTY()
	int32 Revision = 0;

	/* What this account believed before its last revision, and the claim (an event id) that revised it. Unset until revised. */
	UPROPERTY()
	FNarrativeEntityId SupersededDoer;

	UPROPERTY()
	FSoftObjectPath SupersededGroup;

	UPROPERTY()
	float SupersededConfidence = 0.f;

	UPROPERTY()
	uint64 SupersedingClaimId = 0;

	/* The last claim this account stood against, told otherwise and unmoved (Doubted). */
	UPROPERTY()
	uint64 DoubtedClaimId = 0;

	/* The report or claim this version came from (FNarrativeRoot::Reports). 0: first hand, or told before these were kept. */
	UPROPERTY()
	uint64 ReportId = 0;

	/* How much this holder has it to tell, as of SalienceTick: it fades, and halves each time they tell it (Pattern 23). */
	UPROPERTY()
	float Salience = 0.f;

	UPROPERTY()
	int64 SalienceTick = 0;

	/* Whether it blames anyone, one entity or a kind of them. */
	bool NamesDoer() const { return BelievedDoer.IsValid() || BelievedGroup.IsValid(); }

	/* Whether they saw who did it: what no claim overturns (D16). */
	bool SawDoer() const { return Source == ENarrativeAccountSource::Perceived && NamesDoer(); }
};

/** What a root records of its deed, frozen when the deed committed. Entity ids, never actors: it outlives what it names. */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeRootPayload
{
	GENERATED_BODY()

	UPROPERTY()
	ENarrativeEventKind Kind = ENarrativeEventKind::Line;

	UPROPERTY()
	ENarrativeOrigin Origin = ENarrativeOrigin::Autonomous;

	UPROPERTY()
	ENarrativeOutcome Outcome = ENarrativeOutcome::Completed;

	/* Who answers for it. Unset when no one does: an unblamed death. */
	UPROPERTY()
	FNarrativeEntityId Doer;

	/* The event's instigator as recorded: for an unblamed death, the victim. */
	UPROPERTY()
	FNarrativeEntityId Instigator;

	UPROPERTY()
	FNarrativeEntityId Causer;

	UPROPERTY()
	FNarrativeEntityId Target;

	UPROPERTY()
	FNarrativeEntityId Subject;

	UPROPERTY()
	FName DefinitionId;

	UPROPERTY()
	int64 OccurrenceTick = 0;

	UPROPERTY()
	FName Place;

	/* The deed a deception or a confession was about. */
	UPROPERTY()
	uint64 AboutRoot = 0;

	/*
	 * What the deed meant, as it was valued (FNarrativeEvent): a listener values it by these once, through the same
	 * valuation unit its witnesses used. A root saved before these were kept has a strength of 0, and moves no one.
	 */
	UPROPERTY()
	float Strength = 0.f;

	UPROPERTY()
	int32 Stance = 0;

	UPROPERTY()
	FVectorND Location;

	UPROPERTY()
	FNarrativeMask Mask;

	UPROPERTY()
	float TargetMass = 1.f;

	UPROPERTY()
	uint64 ValuationUnitId = 0;

	/* For the Mind panel and trace. */
	UPROPERTY()
	FString Label;
};

/** One telling that gave its listener the account they hold, or changed it: a step of how word travelled (Pattern 23). */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeReportRecord
{
	GENERATED_BODY()

	/* The report's or claim's event id. */
	UPROPERTY()
	uint64 ReportId = 0;

	/* The record the teller had it from when they told it. 0: first hand. Always an earlier one, so a chain ends. */
	UPROPERTY()
	uint64 ParentId = 0;

	UPROPERTY()
	FNarrativeEntityId Teller;

	UPROPERTY()
	FNarrativeEntityId Listener;

	UPROPERTY()
	FName FromPlace;

	UPROPERTY()
	FName ToPlace;

	UPROPERTY()
	int64 SentTick = 0;

	UPROPERTY()
	int64 ArrivedTick = 0;

	UPROPERTY()
	int32 Hops = 0;

	bool CrossedLink() const { return FromPlace != ToPlace; }
};

/**
 * Someone's word on who did a deed, as its listener weighs it: a line's claim, or a report that travelled (TDD B0-I,
 * Pattern 23). Only what was said, and how much it is worth to them; never the truth.
 */
struct NARRATIVEENGINE_API FNarrativeTestimony
{
	/* Who told whom, where and when: kept on the root when it gives the listener their account, or changes it. */
	FNarrativeReportRecord Step;

	/* Who is said to have done it, one entity or a kind of them. */
	FNarrativeEntityId NamedDoer;
	FSoftObjectPath NamedGroup;

	/* It names no one because its teller denies it ("it wasn't me"), not because they can't say. */
	bool bDenial = false;

	/* What the word is worth to the listener. */
	float Confidence = 0.f;

	/* How much the teller had it to tell as they told it. */
	float Salience = 0.f;

	bool NamesDoer() const { return NamedDoer.IsValid() || NamedGroup.IsValid(); }

	/** What Words says, heard where and when it was said. The rest is the caller's to fill in. */
	static FNarrativeTestimony FromWords(const FNarrativeEvent& Words, int64 ArrivedTick);
};

/**
 * One deed that is remembered (TDD §7 Root; B0): its payload, how much it matters, until when it is retold, and the
 * accounts of everyone who knows it. Formed once, when the deed commits, keyed by its event id. A root is never
 * edited; only its accounts are.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeRoot
{
	GENERATED_BODY()

	/* The deed's event id. */
	UPROPERTY()
	uint64 RootId = 0;

	UPROPERTY()
	FNarrativeRootPayload Payload;

	/* |J| times the target's frozen mass. */
	UPROPERTY()
	float Salience = 0.f;

	/* Past this tick it is no longer retold, and is forgotten unless it is the party's own. MAX_int64: never. */
	UPROPERTY()
	int64 HorizonTick = MAX_int64;

	UPROPERTY()
	int64 FormedTick = 0;

	/* One per holder, sorted by holder. */
	UPROPERTY()
	TArray<FNarrativeAccount> Accounts;

	/* How word of it travelled, oldest first. */
	UPROPERTY()
	TArray<FNarrativeReportRecord> Reports;

	const FNarrativeReportRecord* FindReport(uint64 ReportId) const
	{
		return Reports.FindByPredicate([ReportId](const FNarrativeReportRecord& Report) { return Report.ReportId == ReportId; });
	}

	const FNarrativeAccount* FindAccount(const FNarrativeEntityId& Holder) const
	{
		const int32 Index = Algo::BinarySearchBy(Accounts, Holder, [](const FNarrativeAccount& Account) { return Account.Holder; });
		return Index != INDEX_NONE ? &Accounts[Index] : nullptr;
	}

	FNarrativeAccount* FindAccount(const FNarrativeEntityId& Holder)
	{
		const int32 Index = Algo::BinarySearchBy(Accounts, Holder, [](const FNarrativeAccount& Account) { return Account.Holder; });
		return Index != INDEX_NONE ? &Accounts[Index] : nullptr;
	}
};
