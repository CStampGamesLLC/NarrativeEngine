// Copyright Timeless Way Interactive, LLC. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Algo/BinarySearch.h"

// Producer sequences are dense but can commit out of order. A gap is never evidence
// of a commit. Keep disjoint inclusive runs, coalescing only adjacent committed ids.
class FNarrativeCommittedIds
{
public:
	struct FRun
	{
		uint64 First;
		uint64 Last;
	};

	bool Contains(uint64 Id) const
	{
		const int32 At = Algo::LowerBoundBy(Runs, Id, &FRun::Last);
		return Runs.IsValidIndex(At) && Runs[At].First <= Id;
	}

	void Add(uint64 Id)
	{
		const int32 At = Algo::LowerBoundBy(Runs, Id, &FRun::Last);
		if (Runs.IsValidIndex(At) && Runs[At].First <= Id) { return; }

		const bool bLeft = At > 0 && Id - Runs[At - 1].Last == 1;
		const bool bRight = Runs.IsValidIndex(At) && Runs[At].First - Id == 1;
		if (bLeft)
		{
			Runs[At - 1].Last = bRight ? Runs[At].Last : Id;
			if (bRight) { Runs.RemoveAt(At, 1, EAllowShrinking::No); }
		}
		else if (bRight)
		{
			Runs[At].First = Id;
		}
		else
		{
			Runs.Insert(FRun{Id, Id}, At);
		}
	}

	void Reset() { Runs.Reset(); }
	TConstArrayView<FRun> GetRuns() const { return Runs; }

	// Checkpoint reader validates against producer counters before appending.
	bool Append(uint64 First, uint64 Last)
	{
		if (First > Last || (!Runs.IsEmpty() && First <= Runs.Last().Last + 1)) { return false; }
		Runs.Add(FRun{First, Last});
		return true;
	}

private:
	TArray<FRun> Runs;
};
