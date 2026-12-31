// Copyright Timeless Way Interactive, LLC. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NarrativeIds.h"
#include "NarrativeSubmission.generated.h"

/** How a submission ended. */
UENUM(BlueprintType)
enum class ENarrativeSubmissionEnd : uint8
{
	/* Still on its knees. */
	None,
	/* Let go by the victor. */
	Spared,
	/* Killed while helpless. */
	Finished,
	/* No one decided: it got up on its own (healed, or the victor is gone). */
	Recovered,
};

NARRATIVEENGINE_API const TCHAR* LexToString(ENarrativeSubmissionEnd End);

/**
 * A beaten character on its knees, waiting on its victor (TDD Pattern 16): awake, unlike one who is downed, and no
 * longer fighting. What the victor does next is one deed, a mercy or a cruelty, valued once however it is reported.
 */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativeSubmission
{
	GENERATED_BODY()

	UPROPERTY()
	FNarrativeEntityId Loser;

	UPROPERTY()
	FNarrativeEntityId Victor;

	/* An activation id: it names this submission in the campaign, and the deed that ends it. */
	UPROPERTY()
	uint64 SubmissionId = 0;

	UPROPERTY()
	int64 StartTick = 0;

	UPROPERTY()
	ENarrativeSubmissionEnd End = ENarrativeSubmissionEnd::None;

	bool IsActive() const { return End == ENarrativeSubmissionEnd::None; }

	/* What sparing or finishing is valued under: one unit, so one submission is one deed. */
	uint64 GetValuationUnitId() const;
};
