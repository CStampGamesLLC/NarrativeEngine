#include "NarrativePlaces.h"

#include "Misc/DataValidation.h"
#include "NarrativeClock.h"

TOptional<int64> FNarrativePlaceGraph::FindTravelTicks(FName From, FName To, const TSet<FName>& ClosedDoors) const
{
	TOptional<int64> Quickest;
	for (const FNarrativePlaceLink& Link : Links)
	{
		const bool bForward = Link.From == From && Link.To == To;
		const bool bBack = Link.bBothWays && Link.From == To && Link.To == From;
		if (!bForward && !bBack)
		{
			continue;
		}

		const bool bClosed = !Link.Door.IsNone() && ClosedDoors.Contains(Link.Door);
		if (bClosed)
		{
			continue;
		}

		const int64 Authored = NarrativeTime::FromSeconds(Link.TravelSeconds);
		const int64 Ticks = FMath::Max<int64>(1, Authored);
		if (!Quickest.IsSet() || Ticks < Quickest.GetValue())
		{
			Quickest = Ticks;
		}
	}

	return Quickest;
}

void FNarrativePlaceGraph::FindProblems(TArray<FString>& OutProblems) const
{
	TSet<FName> Known;
	for (const FName& Place : Places)
	{
		if (Place.IsNone())
		{
			OutProblems.Add(TEXT("A place has no name."));
			continue;
		}

		bool bRepeated = false;
		Known.Add(Place, &bRepeated);
		if (bRepeated)
		{
			OutProblems.Add(FString::Printf(TEXT("%s is listed twice."), *Place.ToString()));
		}
	}

	TSet<FName> Reached;
	for (const FNarrativePlaceLink& Link : Links)
	{
		const FString Name = FString::Printf(TEXT("%s to %s"), *Link.From.ToString(), *Link.To.ToString());
		const bool bEndsKnown = Known.Contains(Link.From) && Known.Contains(Link.To);
		if (!bEndsKnown)
		{
			OutProblems.Add(FString::Printf(TEXT("The link %s names a place that isn't listed."), *Name));
			continue;
		}

		if (Link.From == Link.To)
		{
			OutProblems.Add(FString::Printf(TEXT("The link %s goes nowhere."), *Name));
			continue;
		}

		const bool bTakesTime = FMath::IsFinite(Link.TravelSeconds) && Link.TravelSeconds > 0.f;
		if (!bTakesTime)
		{
			OutProblems.Add(FString::Printf(TEXT("The link %s needs a travel time above zero."), *Name));
		}

		Reached.Add(Link.To);
		if (Link.bBothWays)
		{
			Reached.Add(Link.From);
		}
	}

	// One place alone needs no way in.
	if (Known.Num() < 2)
	{
		return;
	}

	for (const FName& Place : Places)
	{
		if (!Place.IsNone() && !Reached.Contains(Place))
		{
			OutProblems.Add(FString::Printf(TEXT("No link leads to %s: word never reaches it."), *Place.ToString()));
		}
	}
}

FVector FNarrativePlaceBox::GetClosestPoint(const FVector& Point) const
{
	const FVector Local = Rotation.UnrotateVector(Point - Center);
	const FVector Clamped = Local.BoundToBox(-Extent, Extent);
	return Center + Rotation.RotateVector(Clamped);
}

bool FNarrativePlaceBox::Equals(const FNarrativePlaceBox& Other) const
{
	const bool bSameNames = Level == Other.Level && Place == Other.Place;
	const bool bSameShape = Center.Equals(Other.Center, 0.1) && Extent.Equals(Other.Extent, 0.1);
	return bSameNames && bSameShape && Rotation.Equals(Other.Rotation, 1e-4);
}

FNarrativePlaceMeasure NarrativePlaces::Measure(const FNarrativePlaceBox& A, const FNarrativePlaceBox& B)
{
	// From one to the nearest point of the other and back closes in on where two boxes are nearest, or on a point in both.
	constexpr int32 MaxPasses = 64;
	FVector OnA = A.Center;
	FVector OnB = B.GetClosestPoint(OnA);
	for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
	{
		const FVector Next = A.GetClosestPoint(OnB);
		const bool bSettled = Next.Equals(OnA, 0.01);
		OnA = Next;
		OnB = B.GetClosestPoint(OnA);
		if (bSettled)
		{
			break;
		}
	}

	const double Distance = FVector::Dist(OnA, OnB);
	FNarrativePlaceMeasure Out;
	Out.Gap = Distance <= TouchDistance ? 0.0 : Distance;
	Out.Way[0] = A.Center;
	Out.Way[1] = OnA;
	Out.Way[2] = OnB;
	Out.Way[3] = B.Center;
	Out.Length = FVector::Dist(A.Center, OnA) + Distance + FVector::Dist(OnB, B.Center);
	return Out;
}

TOptional<FNarrativePlaceMeasure> NarrativePlaces::MeasurePlaces(TConstArrayView<FNarrativePlaceBox> Boxes, FName A, FName B)
{
	TOptional<FNarrativePlaceMeasure> Nearest;
	for (const FNarrativePlaceBox& BoxA : Boxes)
	{
		if (BoxA.Place != A)
		{
			continue;
		}

		for (const FNarrativePlaceBox& BoxB : Boxes)
		{
			const bool bComparable = BoxB.Place == B && BoxB.Level == BoxA.Level;
			if (!bComparable)
			{
				continue;
			}

			const FNarrativePlaceMeasure Found = Measure(BoxA, BoxB);
			const bool bNearer = !Nearest.IsSet() || Found.Gap < Nearest->Gap || (Found.Gap == Nearest->Gap && Found.Length < Nearest->Length);
			if (bNearer)
			{
				Nearest = Found;
			}
		}
	}

	return Nearest;
}

namespace
{
	const FNarrativePlaceException* FindBetween(TConstArrayView<FNarrativePlaceException> Exceptions, FName A, FName B)
	{
		return Exceptions.FindByPredicate([A, B](const FNarrativePlaceException& Exception)
		{
			return Exception.IsBetween(A, B);
		});
	}

	/* Every pair's measure, by place index. Unset: endlessly far apart. */
	struct FPairs
	{
		explicit FPairs(int32 InCount) : Count(InCount) { Measures.SetNum(Count * Count); }

		const TOptional<FNarrativePlaceMeasure>& Get(int32 A, int32 B) const { return Measures[A * Count + B]; }

		void Set(int32 A, int32 B, const TOptional<FNarrativePlaceMeasure>& Measure)
		{
			Measures[A * Count + B] = Measure;
			Measures[B * Count + A] = Measure;
		}

		/* No third place is nearer to both than they are to each other. */
		bool AreNeighbours(int32 A, int32 B) const
		{
			const TOptional<FNarrativePlaceMeasure>& Apart = Get(A, B);
			if (!Apart.IsSet())
			{
				return false;
			}

			for (int32 Third = 0; Third < Count; ++Third)
			{
				const TOptional<FNarrativePlaceMeasure>& ToA = Get(A, Third);
				const TOptional<FNarrativePlaceMeasure>& ToB = Get(Third, B);
				const bool bBetween = ToA.IsSet() && ToB.IsSet() && ToA->Gap < Apart->Gap && ToB->Gap < Apart->Gap;
				if (bBetween)
				{
					return false;
				}
			}

			return true;
		}

		int32 Count = 0;
		TArray<TOptional<FNarrativePlaceMeasure>> Measures;
	};

	float TravelSecondsOf(const FNarrativePlaceException* Exception, const TOptional<FNarrativePlaceMeasure>& Measure, double Speed)
	{
		if (Exception && Exception->TravelSeconds > 0.f)
		{
			return Exception->TravelSeconds;
		}

		if (!Measure.IsSet())
		{
			return NarrativePlaces::DefaultTravelSeconds;
		}

		// Whole seconds, so nudging a region doesn't change the graph.
		const double Seconds = Measure->Length / FMath::Max(1.0, Speed);
		return static_cast<float>(FMath::Max(1.0, FMath::RoundToDouble(Seconds)));
	}

	FNarrativePlaceLink MakeLink(FName A, FName B, const FNarrativePlaceException* Exception, float TravelSeconds)
	{
		FNarrativePlaceLink Link;
		Link.From = A;
		Link.To = B;
		Link.TravelSeconds = TravelSeconds;
		if (!Exception)
		{
			return Link;
		}

		Link.Door = Exception->Door;
		Link.bBothWays = !Exception->bOneWay;
		if (Exception->bOneWay)
		{
			Link.From = Exception->From;
			Link.To = Exception->To;
		}

		return Link;
	}
}

FNarrativePlaceGraph NarrativePlaces::Infer(TConstArrayView<FNarrativePlaceBox> Boxes, TConstArrayView<FNarrativePlaceException> Exceptions, double Speed)
{
	FNarrativePlaceGraph Out;
	auto AddPlace = [&Out](FName Place)
	{
		if (!Place.IsNone())
		{
			Out.Places.AddUnique(Place);
		}
	};

	for (const FNarrativePlaceBox& Box : Boxes)
	{
		AddPlace(Box.Place);
	}

	for (const FNarrativePlaceException& Exception : Exceptions)
	{
		if (Exception.Rule == ENarrativePlaceLinkRule::Always)
		{
			AddPlace(Exception.From);
			AddPlace(Exception.To);
		}
	}

	// By name, so the asset reads and diffs the same whatever order the level loads in.
	Out.Places.Sort(FNameLexicalLess());

	const int32 Count = Out.Places.Num();
	FPairs Pairs(Count);
	for (int32 A = 0; A < Count; ++A)
	{
		for (int32 B = A + 1; B < Count; ++B)
		{
			const FNarrativePlaceException* Exception = FindBetween(Exceptions, Out.Places[A], Out.Places[B]);
			const bool bNever = Exception && Exception->Rule == ENarrativePlaceLinkRule::Never;
			if (!bNever)
			{
				Pairs.Set(A, B, MeasurePlaces(Boxes, Out.Places[A], Out.Places[B]));
			}
		}
	}

	for (int32 A = 0; A < Count; ++A)
	{
		for (int32 B = A + 1; B < Count; ++B)
		{
			const FNarrativePlaceException* Exception = FindBetween(Exceptions, Out.Places[A], Out.Places[B]);
			const bool bAlways = Exception && Exception->Rule == ENarrativePlaceLinkRule::Always;
			if (!bAlways && !Pairs.AreNeighbours(A, B))
			{
				continue;
			}

			const float TravelSeconds = TravelSecondsOf(Exception, Pairs.Get(A, B), Speed);
			Out.Links.Add(MakeLink(Out.Places[A], Out.Places[B], Exception, TravelSeconds));
		}
	}

	return Out;
}

#if WITH_EDITOR
bool UNarrativePlaceGraphDef::SetLevelBoxes(FName Level, TArray<FNarrativePlaceBox> InBoxes)
{
	for (FNarrativePlaceBox& Box : InBoxes)
	{
		Box.Level = Level;
	}

	// Actors load in any order: without one of its own, opening the level would change the asset.
	InBoxes.Sort([](const FNarrativePlaceBox& A, const FNarrativePlaceBox& B)
	{
		if (A.Place != B.Place)
		{
			return A.Place.LexicalLess(B.Place);
		}

		if (A.Center.X != B.Center.X)
		{
			return A.Center.X < B.Center.X;
		}

		return A.Center.Y < B.Center.Y;
	});

	TArray<FNarrativePlaceBox> Before;
	TArray<FNarrativePlaceBox> Others;
	for (const FNarrativePlaceBox& Box : Boxes)
	{
		TArray<FNarrativePlaceBox>& Side = Box.Level == Level ? Before : Others;
		Side.Add(Box);
	}

	bool bSame = Before.Num() == InBoxes.Num();
	for (int32 Index = 0; bSame && Index < InBoxes.Num(); ++Index)
	{
		bSame = Before[Index].Equals(InBoxes[Index]);
	}

	if (bSame)
	{
		return false;
	}

	Boxes = MoveTemp(Others);
	Boxes.Append(InBoxes);
	Rebuild();
	return true;
}

void UNarrativePlaceGraphDef::Rebuild()
{
	Graph = NarrativePlaces::Infer(Boxes, Exceptions, WordSpeed);
}

const FNarrativePlaceException* UNarrativePlaceGraphDef::FindException(FName A, FName B) const
{
	return FindBetween(Exceptions, A, B);
}

FNarrativePlaceException& UNarrativePlaceGraphDef::FindOrAddException(FName A, FName B)
{
	const int32 Index = Exceptions.IndexOfByPredicate([A, B](const FNarrativePlaceException& Exception)
	{
		return Exception.IsBetween(A, B);
	});
	if (Index != INDEX_NONE)
	{
		return Exceptions[Index];
	}

	FNarrativePlaceException& Added = Exceptions.AddDefaulted_GetRef();
	Added.From = A;
	Added.To = B;
	return Added;
}

void UNarrativePlaceGraphDef::TidyExceptions()
{
	Exceptions.RemoveAll([](const FNarrativePlaceException& Exception)
	{
		return Exception.IsEmpty();
	});
	Rebuild();
}

void UNarrativePlaceGraphDef::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);

	// Not tidied: a row being typed in is still empty.
	Rebuild();
}

void UNarrativePlaceGraphDef::PostEditUndo()
{
	Super::PostEditUndo();
	Rebuild();
}

EDataValidationResult UNarrativePlaceGraphDef::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	TArray<FString> Problems;
	Graph.FindProblems(Problems);
	for (const FString& Problem : Problems)
	{
		Context.AddError(FText::FromString(Problem));
	}

	// A misspelt or renamed place: an Always exception would make a place no one can be in, the others do nothing.
	for (const FNarrativePlaceException& Exception : Exceptions)
	{
		for (const FName& End : {Exception.From, Exception.To})
		{
			const bool bHasBox = Boxes.ContainsByPredicate([End](const FNarrativePlaceBox& Box) { return Box.Place == End; });
			if (!bHasBox)
			{
				Context.AddWarning(FText::FromString(FString::Printf(TEXT("The exception %s to %s: no region is named %s."),
					*Exception.From.ToString(), *Exception.To.ToString(), *End.ToString())));
			}
		}
	}

	return Problems.IsEmpty() ? Result : EDataValidationResult::Invalid;
}
#endif
