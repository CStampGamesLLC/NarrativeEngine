#pragma once

#include "CoreMinimal.h"
#include "NarrativeIds.h"
#include "NarrativeWord.generated.h"

/** Work the campaign owes at a later tick (TDD Pattern 22). A telling already on its way is a pending fact, not one of these. */
UENUM()
enum class ENarrativeWorkKind : uint8
{
	/* A root passed its horizon: it is forgotten, unless it is the party's own history. */
	ExpireRoot,
	/* Holder has a moment to pass on what it knows. */
	Tell,
};

/** One piece of scheduled work. Its whole identity is its order, so what falls due together runs the same way every time. */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeScheduledWork
{
	GENERATED_BODY()

	UPROPERTY()
	int64 DueTick = 0;

	UPROPERTY()
	ENarrativeWorkKind Kind = ENarrativeWorkKind::Tell;

	/* Tell. */
	UPROPERTY()
	FNarrativeEntityId Holder;

	/* ExpireRoot. */
	UPROPERTY()
	uint64 RootId = 0;

	bool operator<(const FNarrativeScheduledWork& Other) const;
};

/**
 * How word of deeds travels (TDD Pattern 23). Configuration, not truth: the game sets it, and every number is a Candidate.
 * One holder tells one root at most log2(MaxSalience / SalienceFloor) times, about 8, so a story's tellings are bounded by
 * its knowers.
 */
struct NARRATIVEENGINE_API FNarrativeWordSettings
{
	/* Off: no one passes anything on, and roots never expire (every preset before WorldReturn). */
	bool bEnabled = false;

	/* Mean game seconds between a holder's chances to tell something. */
	double TellInterval = 45.0;

	/* Chance to tell at each, per unit of salience, times (1 + how strongly the teller feels about the doer). */
	double TellRate = 0.5;
	double MaxTellChance = 0.8;

	/* |J| times mass that counts as one unit of salience, and the most any deed counts for. */
	double SalienceUnit = 0.5;
	double MaxSalience = 4.0;

	/* A story fades by e over this many game seconds, halves for its teller at each telling, and below the floor isn't told. */
	double SalienceMemory = 1800.0;
	double TellDecay = 0.5;
	double SalienceFloor = 0.02;

	/* Retellings from the deed: past this, no one passes it on. */
	int32 MaxHops = 6;

	/* Game seconds a telling takes when both are in one place. */
	double LocalTellSeconds = 2.0;

	/* Game seconds a deed is retold after it formed. */
	double Horizon = 7200.0;

	/* Tellings that may set out in one game second, everywhere. Past it they wait for the next. */
	int32 MaxTellsPerSecond = 20;

	/* Tellings on their way at once. Past it a new one is refused, and counted. */
	int32 MaxTellsUnderWay = 2048;
};
