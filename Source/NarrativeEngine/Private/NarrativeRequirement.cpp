#include "NarrativeRequirement.h"

#include "GameFramework/Actor.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "NarrativeRequirement"

UWorld* FNarrativeRequirementContext::GetWorld() const
{
	if (const AActor* Actor = Holder.Get())
	{
		return Actor->GetWorld();
	}
	if (const AActor* Actor = Counterpart.Get())
	{
		return Actor->GetWorld();
	}
	return nullptr;
}

bool FNarrativeRequirementContext::IsMember(const AActor* Actor) const
{
	return Actor && Party.ContainsByPredicate([Actor](const TWeakObjectPtr<AActor>& Member) { return Member.Get() == Actor; });
}

FNarrativeRequirementContext FNarrativeRequirementContext::AsCompany() const
{
	FNarrativeRequirementContext Whole = *this;
	if (!Company.IsEmpty())
	{
		Whole.Party = Company;
	}

	return Whole;
}

FNarrativeDeedReference FNarrativeRequirement::RecheckDeed(const FNarrativeRequirementContext& Context, uint64 RootId) const
{
	const FNarrativeDeedReference Deed = FindDeed(Context);
	if (Deed.RootId != RootId)
	{
		return FNarrativeDeedReference();
	}

	return Deed;
}

namespace NarrativeRequirements
{
	bool AllMet(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, const FNarrativeRequirementContext& Context, const FNarrativeRequirement** OutFailed)
	{
		for (const TInstancedStruct<FNarrativeRequirement>& Entry : Requirements)
		{
			const FNarrativeRequirement* Rule = Entry.GetPtr();
			if (!Rule || !Rule->CanJudgeNow() || !Rule->IsMetNow(Context))
			{
				if (OutFailed)
				{
					*OutFailed = Rule;
				}
				return false;
			}
		}
		return true;
	}

	FNarrativeDeedReference FindDeed(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, const FNarrativeRequirementContext& Context)
	{
		for (const TInstancedStruct<FNarrativeRequirement>& Entry : Requirements)
		{
			const FNarrativeRequirement* Rule = Entry.GetPtr();
			if (!Rule || !Rule->RefersToDeed())
			{
				continue;
			}

			const FNarrativeDeedReference Deed = Rule->FindDeed(Context);
			if (Deed.RootId != 0)
			{
				return Deed;
			}
		}

		return FNarrativeDeedReference();
	}

	/* The one that decides which deed a card is about. */
	static const FNarrativeRequirement* FindDeedRule(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements)
	{
		for (const TInstancedStruct<FNarrativeRequirement>& Entry : Requirements)
		{
			const FNarrativeRequirement* Rule = Entry.GetPtr();
			if (Rule && Rule->RefersToDeed())
			{
				return Rule;
			}
		}

		return nullptr;
	}

	FNarrativeDeedReference RecheckDeed(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, const FNarrativeRequirementContext& Context, uint64 RootId)
	{
		const FNarrativeRequirement* Rule = FindDeedRule(Requirements);
		if (!Rule)
		{
			return FNarrativeDeedReference();
		}

		return Rule->RecheckDeed(Context, RootId);
	}

	bool MeanSpeakerDidIt(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements)
	{
		const FNarrativeRequirement* Rule = FindDeedRule(Requirements);
		return Rule && Rule->MeansSpeakerDidIt();
	}

	bool AnyRefersToDeed(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements)
	{
		return FindDeedRule(Requirements) != nullptr;
	}

#if WITH_EDITOR
	void ValidateJudgedNow(TConstArrayView<TInstancedStruct<FNarrativeRequirement>> Requirements, FDataValidationContext& Context, const FString& Where)
	{
		for (int32 Index = 0; Index < Requirements.Num(); ++Index)
		{
			const FNarrativeRequirement* Rule = Requirements[Index].GetPtr();
			const FString Here = FString::Printf(TEXT("%s, requirement %d"), *Where, Index);
			if (!Rule)
			{
				Context.AddError(FText::Format(LOCTEXT("EmptyRequirement", "{0} is empty: pick a requirement type."), FText::FromString(Here)));
				continue;
			}
			if (!Rule->CanJudgeNow())
			{
				Context.AddError(FText::Format(LOCTEXT("NoNow", "{0} ({1}) counts deeds since something began: it has no \"now\" to judge here."),
					FText::FromString(Here), FText::FromString(Rule->Describe())));
			}
			Rule->Validate(Context, Here);
		}
	}
#endif
}

#undef LOCTEXT_NAMESPACE
