#pragma once

#include "CoreMinimal.h"
#include "NarrativeIds.h"
#include "NarrativeLearning.h"
#include "NarrativeMask.h"
#include "NarrativeVector.h"

/** A card anyone could know a character might say: what an observer weighs a line against (TDD Pattern 12). */
struct NARRATIVEENGINE_API FNarrativeCatalogCard
{
	/** Its asset path, as events name it (FNarrativeEvent::DefinitionId), and its idea. */
	FName Id;
	FName Family;

	FVectorND Location;
	FNarrativeMask Mask;
	double Sigma = 5.0;

	/** +1 warming, -1 provoking, 0 no deed (J = 0). */
	int32 Sign = 0;

	/** ENarrativeDialogTarget bits. */
	int32 TargetTypes = 0;
};

/**
 * What may be said, by public constraints only: the cards whose legality anyone can judge, and what each kind of
 * character's repertoire withholds. Mechanics and cards with private conditions (a requirement, once per addressee) stay
 * out: hearing one tells a listener nothing about where its speaker stands. Configuration, set by the game.
 */
struct NARRATIVEENGINE_API FNarrativeChoiceCatalog
{
	TArray<FNarrativeCatalogCard> Cards;

	/** By entity definition, the cards its repertoire doesn't grant. */
	TMap<FSoftObjectPath, TSet<FName>> Withheld;
};

/** Whether beliefs are updated from what is said, and from whom (TDD Patterns 12, 15). Configuration, not truth. */
struct NARRATIVEENGINE_API FNarrativeLearningSettings
{
	bool bEnabled = false;

	/** Evidence weight of player-directed choices, read as picks from an Offer (M10). 0: they surprise, and teach nothing. */
	double PlayerDirectedWeight = 1.0;

	int32 Samples = NarrativeLearning::DefaultSamples;

	bool operator==(const FNarrativeLearningSettings& Other) const = default;
};
