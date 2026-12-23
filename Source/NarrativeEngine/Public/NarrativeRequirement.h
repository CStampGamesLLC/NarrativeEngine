#pragma once

#include "CoreMinimal.h"
#include "NarrativeIds.h"
#include "StructUtils/InstancedStruct.h"
#include "NarrativeRequirement.generated.h"

class AActor;
class FDataValidationContext;
class UWorld;

/**
 * Whom a narrative requirement is judged for. The holder is whose requirement it is: a quest's receiver, a dialog card's
 * speaker. The counterpart is the other side of the exchange: the quest's giver, the card's addressee (null when talking
 * to oneself). The party is whose state and deeds count: the holder's party, or the holder alone.
 *
 * Progress may be personal (a quest without shared progress, a lesson for the leader): Party is then the holder alone,
 * and Company keeps the holder's whole party for requirements about the party itself (who is in it, its quest books).
 */
struct NARRATIVEENGINE_API FNarrativeRequirementContext
{
	TWeakObjectPtr<AActor> Holder;
	TWeakObjectPtr<AActor> Counterpart;
	TArray<TWeakObjectPtr<AActor>> Party;

	/** The holder's whole party when Party is narrowed to the holder. Empty: Party is the whole party. */
	TArray<TWeakObjectPtr<AActor>> Company;

	UWorld* GetWorld() const;

	bool IsMember(const AActor* Actor) const;

	/** This context with Party widened to the whole party (Company): for requirements about the party itself. */
	FNarrativeRequirementContext AsCompany() const;

	/** Calls Fn(AActor&) for each party member still in play. */
	template <typename FnType>
	void ForEachMember(FnType&& Fn) const
	{
		for (const TWeakObjectPtr<AActor>& Member : Party)
		{
			if (AActor* Actor = Member.Get())
			{
				Fn(*Actor);
			}
		}
	}
};

/** The remembered deed a requirement matched (TDD B0-G): what a line on that card is about. */
struct NARRATIVEENGINE_API FNarrativeDeedReference
{
	/** 0: none. */
	uint64 RootId = 0;

	/** Who a line on that card names as the doer by being said: the addressee of an accusation. Unset: it names no one. */
	FNarrativeEntityId NamedDoer;
};

/**
 * One condition on a piece of narrative: a quest's narrative requirements, a dialog card's requirements. Concrete
 * requirements are USTRUCTs deriving from this, held as TInstancedStruct<FNarrativeRequirement>, so any module adds one
 * without this one knowing it (Quests adds its whole vocabulary through FQuestRequirement).
 *
 * A requirement reads the world as it stands and never changes it: it may be judged many times a frame, once per card
 * a hand considers.
 */
USTRUCT(BlueprintType)
struct NARRATIVEENGINE_API FNarrativeRequirement
{
	GENERATED_BODY()

	virtual ~FNarrativeRequirement() = default;

	/** Whether it has a "now" to judge. A deed counted since something began (a quest objective's kill count) doesn't. */
	virtual bool CanJudgeNow() const { return true; }

	/** Whether it holds now, for Context. One that can't judge now: false. */
	virtual bool IsMetNow(const FNarrativeRequirementContext& Context) const { return false; }

	/** Whether it is about a deed, so that a card it stands on can be. */
	virtual bool RefersToDeed() const { return false; }

	/** The deed that makes it hold now, for one that is about a deed. None when it doesn't hold. */
	virtual FNarrativeDeedReference FindDeed(const FNarrativeRequirementContext& Context) const { return FNarrativeDeedReference(); }

	/**
	 * The same reference for RootId, if that very deed still makes it hold; none otherwise. A card shown about one deed is
	 * said about that one, so a different deed meeting the requirement by then doesn't count. One that can hold through
	 * several deeds at once overrides this: the base only knows the one FindDeed picks.
	 */
	virtual FNarrativeDeedReference RecheckDeed(const FNarrativeRequirementContext& Context, uint64 RootId) const;

	/** Whether holding means the speaker did the deed, as they know it: owning up to it is then no lie. */
	virtual bool MeansSpeakerDidIt() const { return false; }

	/** One line for logs, traces and dev panels. */
	virtual FString Describe() const { return TEXT("requirement"); }

#if WITH_EDITOR
	/** Authoring mistakes this requirement can see on its own. Where says which list it stands in. */
	virtual void Validate(FDataValidationContext& Context, const FString& Where) const {}
#endif
};

namespace NarrativeRequirements
{
	/** Whether every requirement holds now. An empty entry or one that can't judge now fails. OutFailed names the first that failed. */
	NARRATIVEENGINE_API bool AllMet(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, const FNarrativeRequirementContext& Context,
		const FNarrativeRequirement** OutFailed = nullptr);

	/** The deed the first requirement about one matches now: with several on a card, the order they stand in decides. */
	NARRATIVEENGINE_API FNarrativeDeedReference FindDeed(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, const FNarrativeRequirementContext& Context);

	/** FindDeed for a card already about RootId: the first requirement about a deed, rechecked against that one. */
	NARRATIVEENGINE_API FNarrativeDeedReference RecheckDeed(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, const FNarrativeRequirementContext& Context, uint64 RootId);

	/** Whether the deed they find is always one the speaker did, as they know it. */
	NARRATIVEENGINE_API bool MeanSpeakerDidIt(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements);

	/** Whether any of them is about a deed. */
	NARRATIVEENGINE_API bool AnyRefersToDeed(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements);

#if WITH_EDITOR
	/** Validates a requirement list a card or asset judges now: no empty entries, none without a now, each one's own checks. */
	NARRATIVEENGINE_API void ValidateJudgedNow(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, FDataValidationContext& Context, const FString& Where);
#endif
}
