#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "Engine/DataAsset.h"
#include "NarrativePlaces.generated.h"

/** A way from one place to another (TDD Pattern 22). A door along it is the link's state: closed, no word sets out. */
USTRUCT(BlueprintType)
struct NARRATIVEENGINE_API FNarrativePlaceLink
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places")
	FName From;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places")
	FName To;

	/** Game seconds word takes from From to To. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places", meta = (ClampMin = "0.001", Units = "s"))
	float TravelSeconds = 60.f;

	/** The way back takes as long. Off: one way only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places")
	bool bBothWays = true;

	/** The door this way goes through, by name; several links may share one. Empty: always open. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places")
	FName Door;

	bool operator==(const FNarrativePlaceLink& Other) const = default;
};

/**
 * Where characters can be, and how word gets between (TDD Pattern 22): regions about as big as a conversation carries, and
 * the links between them. It says who may meet, never who sees what: witnesses are perception's business.
 */
USTRUCT(BlueprintType)
struct NARRATIVEENGINE_API FNarrativePlaceGraph
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places")
	TArray<FName> Places;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Places", meta = (TitleProperty = "{From} to {To}"))
	TArray<FNarrativePlaceLink> Links;

	bool operator==(const FNarrativePlaceGraph& Other) const = default;

	/** Ticks along the quickest open link straight from From to To, at least 1; unset when there is none. */
	TOptional<int64> FindTravelTicks(FName From, FName To, const TSet<FName>& ClosedDoors) const;

	/** What is wrong with it: repeated or unnamed places, links to nowhere, no travel time, places nothing reaches. Empty: sound. */
	void FindProblems(TArray<FString>& OutProblems) const;
};

/** What an author says about the way between two places, over what the level's layout says. */
UENUM(BlueprintType)
enum class ENarrativePlaceLinkRule : uint8
{
	/** Linked when the regions are neighbours. */
	Inferred,
	/** Always linked: a ferry, a tunnel, a place in another level. */
	Always,
	/** Never linked: a cliff between them. Word finds the next nearest way round. */
	Never,
};

/** One pair of places whose way the layout gets wrong, or can't know: a door, a slow climb, a one-way drop. */
USTRUCT(BlueprintType)
struct NARRATIVEENGINE_API FNarrativePlaceException
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places")
	FName From;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places")
	FName To;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places")
	ENarrativePlaceLinkRule Rule = ENarrativePlaceLinkRule::Inferred;

	/** Game seconds word takes. 0: measured from the regions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places", meta = (ClampMin = "0", Units = "s"))
	float TravelSeconds = 0.f;

	/** Only from From to To. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places")
	bool bOneWay = false;

	/** The door this way goes through, by name. Empty: always open. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places")
	FName Door;

	bool IsBetween(FName A, FName B) const { return (From == A && To == B) || (From == B && To == A); }

	/** It says nothing the layout doesn't. */
	bool IsEmpty() const { return Rule == ENarrativePlaceLinkRule::Inferred && TravelSeconds <= 0.f && !bOneWay && Door.IsNone(); }
};

/** One region as it stands in its level. A place may be several. */
USTRUCT()
struct NARRATIVEENGINE_API FNarrativePlaceBox
{
	GENERATED_BODY()

	/** The level it is in: how far apart two are means something only within one. */
	UPROPERTY()
	FName Level;

	UPROPERTY()
	FName Place;

	UPROPERTY()
	FVector Center = FVector::ZeroVector;

	UPROPERTY()
	FQuat Rotation = FQuat::Identity;

	/** Half its size, scaled. */
	UPROPERTY()
	FVector Extent = FVector::ZeroVector;

	FVector GetClosestPoint(const FVector& Point) const;
	bool Equals(const FNarrativePlaceBox& Other) const;
};

/** How two places lie to each other, in centimetres. */
struct NARRATIVEENGINE_API FNarrativePlaceMeasure
{
	/* Between their nearest sides. 0 when they touch, or as good as. */
	double Gap = 0.0;
	/* The way word goes: the middle of one, its nearest point to the other, the other's nearest point to it, its middle. */
	TStaticArray<FVector, 4> Way{InPlace, FVector::ZeroVector};
	double Length = 0.0;
};

/** The place graph as a level's layout has it. */
namespace NarrativePlaces
{
	/** Regions this near are touching: no one lays them edge to edge exactly. */
	constexpr double TouchDistance = 200.0;

	/** A link neither the layout nor an author gives a time. */
	constexpr float DefaultTravelSeconds = 60.f;

	NARRATIVEENGINE_API FNarrativePlaceMeasure Measure(const FNarrativePlaceBox& A, const FNarrativePlaceBox& B);

	/** The nearest two boxes of the places; unset when they share no level. */
	NARRATIVEENGINE_API TOptional<FNarrativePlaceMeasure> MeasurePlaces(TConstArrayView<FNarrativePlaceBox> Boxes, FName A, FName B);

	/**
	 * Every place with a box or an Always exception, and the links between neighbours: two places are neighbours unless a
	 * third is nearer to both of them than they are to each other. That needs no distance to be set, so it holds for rooms
	 * and for valleys, and it leaves no place of a level cut off. A pair ruled Never counts as endlessly far apart, so the next
	 * nearest way takes its place. Word covers Speed centimetres a second.
	 */
	NARRATIVEENGINE_API FNarrativePlaceGraph Infer(TConstArrayView<FNarrativePlaceBox> Boxes, TConstArrayView<FNarrativePlaceException> Exceptions, double Speed);
}

/**
 * The place graph of a campaign's world. No one draws it: the regions placed in its levels are measured as they are edited
 * (Tools, UNarrativePlaceEditorSubsystem), and the graph follows. Exceptions holds only what the layout gets wrong.
 */
UCLASS(BlueprintType)
class NARRATIVEENGINE_API UNarrativePlaceGraphDef : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Read-only: made from the regions and the exceptions. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Places", meta = (ShowOnlyInnerProperties))
	FNarrativePlaceGraph Graph;

	/** Easier from a region's Details panel, under Connections. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places", meta = (TitleProperty = "{From} to {To}: {Rule}"))
	TArray<FNarrativePlaceException> Exceptions;

	/** How fast word travels, in centimetres a second: about a walk. Links without a time of their own take it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Places", meta = (ClampMin = "1", Units = "cm/s"))
	float WordSpeed = 300.f;

#if WITH_EDITORONLY_DATA
	/** Every region of every level, as last measured. */
	UPROPERTY()
	TArray<FNarrativePlaceBox> Boxes;
#endif

#if WITH_EDITOR
	/** Replaces Level's regions, leaving other levels' as they are, and infers the graph again. False when nothing changed. */
	bool SetLevelBoxes(FName Level, TArray<FNarrativePlaceBox> InBoxes);
	void Rebuild();

	const FNarrativePlaceException* FindException(FName A, FName B) const;
	/** The exception between A and B, added (From A) when there is none. Follow an edit with TidyExceptions. */
	FNarrativePlaceException& FindOrAddException(FName A, FName B);
	/** Drops the exceptions that say nothing, and infers the graph again. */
	void TidyExceptions();

	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual void PostEditUndo() override;
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
