#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "NarrativeRequirement.h"
#include "NarrativeVendorDef.generated.h"

class UNarrativeSubjectDef;

/** Why a vendor won't show its wares to someone, and what it says then. */
USTRUCT(BlueprintType)
struct NARRATIVEENGINE_API FNarrativeVendorRefusal
{
	GENERATED_BODY()

	/**
	 * All must hold. The vendor is the one they are judged for: in Knows Deed the speaker is the vendor and the addressee is
	 * whoever asks. "They gave a troll something": Knows Deed, Kind Gift, Doer Addressee, Target the trolls' faction.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vendor", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<FNarrativeRequirement>> Requirements;

	/** What the player reads: "I heard who you hand coffee to." Say enough that they can guess the deed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vendor")
	FText Words;
};

/** What a character sells, and to whom it won't (TDD B0). A character is a vendor when its entity definition names one. */
UCLASS(BlueprintType)
class NARRATIVEENGINE_API UNarrativeVendorDef : public UDataAsset
{
	GENERATED_BODY()

public:
	/** What it shows, in order. There are no prices yet: nothing is paid with. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vendor")
	TArray<TObjectPtr<UNarrativeSubjectDef>> Wares;

	/** Checked in order: the first that holds refuses. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vendor")
	TArray<FNarrativeVendorRefusal> Refusals;

	/** What it says to someone it merely thinks too little of (Gate.SeeWares). Empty: a plain line. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vendor")
	FText UnwillingWords;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
