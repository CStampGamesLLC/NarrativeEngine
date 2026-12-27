#include "NarrativeVendorDef.h"

#include "Misc/DataValidation.h"
#include "NarrativeStaticData.h"

#if WITH_EDITOR
EDataValidationResult UNarrativeVendorDef::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	const uint32 ErrorsBefore = Context.GetNumErrors();
	for (int32 Index = 0; Index < Refusals.Num(); ++Index)
	{
		const FNarrativeVendorRefusal& Refusal = Refusals[Index];
		const FString Where = FString::Printf(TEXT("Refusals[%d]"), Index);
		NarrativeRequirements::ValidateJudgedNow(Refusal.Requirements, Context, Where);
		if (Refusal.Requirements.IsEmpty())
		{
			Context.AddError(FText::Format(NSLOCTEXT("NarrativeVendorDef", "RefusesAll", "{0} has no requirements: it would refuse everyone."), FText::FromString(Where)));
		}

		if (Refusal.Words.IsEmpty())
		{
			Context.AddWarning(FText::Format(NSLOCTEXT("NarrativeVendorDef", "Wordless", "{0} says nothing: the player can't tell why they were refused."), FText::FromString(Where)));
		}
	}

	if (Wares.Contains(nullptr))
	{
		Context.AddError(NSLOCTEXT("NarrativeVendorDef", "EmptyWare", "Wares has an empty entry."));
	}

	return Context.GetNumErrors() > ErrorsBefore ? EDataValidationResult::Invalid : Result;
}
#endif
