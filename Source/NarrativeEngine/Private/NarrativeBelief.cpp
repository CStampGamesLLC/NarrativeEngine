// Copyright Timeless Way Interactive, LLC. All Rights Reserved.

#include "NarrativeCampaign.h"
#include "NarrativeLearning.h"
#include "NarrativeMath.h"
#include "NarrativeStaticData.h"

/* The campaign's half of belief updating (TDD Patterns 12, 14, 15): who learns what from which line, and when. The arithmetic is NarrativeLearning's. */

namespace
{
	/* A belief can't be surer than this: the filter divides by it. */
	constexpr double MinVariance = 1e-6;

	/* Whether an observer can read anything into how Fact was chosen. A forced act says nothing about who did it (Pattern 15). */
	bool IsModeledChoice(const FNarrativeEvent& Fact)
	{
		const bool bSpoken = Fact.Kind == ENarrativeEventKind::Line || Fact.Kind == ENarrativeEventKind::Silence;
		const bool bChosen = Fact.Selection != ENarrativeSelection::None && Fact.Origin != ENarrativeOrigin::Forced;
		const bool bToSomeoneElse = Fact.Target.IsValid() && Fact.Target != Fact.Instigator;
		return bSpoken && bChosen && bToSomeoneElse;
	}
}

const FNarrativeSurpriseBand* FNarrativeMindSheet::FindSurpriseBand(double DeltaSurprise) const
{
	const FNarrativeSurpriseBand* Best = nullptr;
	for (const FNarrativeSurpriseBand& Band : SurpriseBands)
	{
		const bool bReached = DeltaSurprise >= Band.Threshold;
		if (!bReached)
		{
			continue;
		}

		if (!Best || Band.Threshold > Best->Threshold)
		{
			Best = &Band;
		}
	}
	return Best;
}

void FNarrativeCampaign::SetChoiceCatalog(const FNarrativeChoiceCatalog& InCatalog)
{
	Catalog = InCatalog;
	CatalogAxes = FNarrativeMask();
	for (const FNarrativeCatalogCard& Card : Catalog.Cards)
	{
		for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Card.Mask.Axes)
		{
			CatalogAxes.Add(Axis);
		}
	}

	// By name, so the samples each axis draws don't depend on which card loaded first.
	CatalogAxes.Axes.Sort([](const TSoftObjectPtr<UNarrativeBasisVector>& A, const TSoftObjectPtr<UNarrativeBasisVector>& B)
	{
		return A.ToSoftObjectPath().ToString() < B.ToSoftObjectPath().ToString();
	});
	Catalog.Cards.Sort([](const FNarrativeCatalogCard& A, const FNarrativeCatalogCard& B) { return A.Id.LexicalLess(B.Id); });

	CatalogSlots.Reset();
	CatalogLocations.Reset();
	for (const FNarrativeCatalogCard& Card : Catalog.Cards)
	{
		TArray<int32>& Slots = CatalogSlots.AddDefaulted_GetRef();
		for (const TSoftObjectPtr<UNarrativeBasisVector>& Axis : Card.Mask.Axes)
		{
			Slots.Add(CatalogAxes.Axes.Find(Axis));
		}
		Card.Mask.Gather(Card.Location, CatalogLocations.AddDefaulted_GetRef());
	}
}

bool FNarrativeCampaign::SupposeOpportunity(const FNarrativeEntityId& Observer, const FNarrativeEntityId& Actor, const FNarrativeEntityId& Addressee,
	NarrativeLearning::FOpportunity& OutOpportunity, TArray<FName>& OutCards) const
{
	OutOpportunity = NarrativeLearning::FOpportunity();
	OutCards.Reset();
	const FNarrativeEntityRecord* ActorRecord = Entities.Find(Actor);
	const FNarrativeEntityRecord* AddresseeRecord = Entities.Find(Addressee);
	const FNarrativeEntityRecord* Self = Entities.Find(Observer);
	if (!ActorRecord || !AddresseeRecord || !Self || Catalog.Cards.IsEmpty())
	{
		return false;
	}

	// How the actor sees its addressee, as far as the observer can tell: a first meeting's impression, from the addressee's
	// public archetype and the actor's own share, for which the observer reads its first impression of the actor.
	TArray<double> ActorImpression;
	TArray<double> ActorSpread;
	if (!ReadFirstImpression(Observer, Actor, CatalogAxes, ActorImpression, ActorSpread))
	{
		return false;
	}

	const FNarrativeMind* Mind = Minds.Find(Observer);
	const FNarrativeMindSheet DefaultSheet;
	const FNarrativeMindSheet& Sheet = Mind ? Mind->Sheet : DefaultSheet;
	TArray<double> Stereotype;
	CatalogAxes.Gather(AddresseeRecord->ArchetypeLocation, Stereotype);
	const TConstArrayView<double> StereotypeView(Stereotype);
	TArray<double> Supposed;
	Supposed.SetNumZeroed(CatalogAxes.Num());
	NarrativeMath::FirstImpressionMean(ActorImpression, &StereotypeView, Sheet.PriorSelfWeight, Supposed);
	const double SupposedVariance = FMath::Square(static_cast<double>(Sheet.PriorSpread));

	const bool bMember = AreCoMembers(Actor, Addressee);
	const ENarrativeDialogTarget Target = bMember ? ENarrativeDialogTarget::PartyMember : ENarrativeDialogTarget::NonMember;
	const TSet<FName>* Withheld = Catalog.Withheld.Find(ActorRecord->TemplateId);

	const NarrativeChoice::FParams Params;
	OutOpportunity.SilenceUtility = Params.SilenceUtility;
	OutOpportunity.ReachFloor = Params.ReachFloor;
	TMap<FName, int32> Families;
	TArray<double> Mean;
	TArray<double> Variance;
	for (int32 Index = 0; Index < Catalog.Cards.Num(); ++Index)
	{
		const FNarrativeCatalogCard& Card = Catalog.Cards[Index];
		const bool bWithheld = Withheld && Withheld->Contains(Card.Id);
		const bool bForAddressee = (Card.TargetTypes & static_cast<int32>(Target)) != 0;
		if (bWithheld || !bForAddressee)
		{
			continue;
		}

		NarrativeLearning::FWording& Wording = OutOpportunity.Wordings.AddDefaulted_GetRef();
		Wording.Family = Families.FindOrAdd(Card.Family, Families.Num());
		Wording.Axes = CatalogSlots[Index];
		Wording.Location = CatalogLocations[Index];
		Wording.Sigma = Card.Sigma;
		Wording.Sign = Card.Sign;

		// Its worth beyond the actor's own reach: relevance to that addressee. The actor's affinity is private, so stance adds nothing.
		Mean.Reset();
		for (const int32 Slot : Wording.Axes)
		{
			Mean.Add(Supposed[Slot]);
		}
		Variance.Init(SupposedVariance, Mean.Num());
		Wording.Bias = NarrativeChoice::LogExpectedReachPow(Mean, Variance, Wording.Location, Card.Sigma, Params.Beta * Params.Eta) / Params.Beta;
		OutCards.Add(Card.Id);
	}
	OutOpportunity.NumFamilies = Families.Num();
	return !OutCards.IsEmpty();
}

void FNarrativeCampaign::GatherEvidence(int64 Tick, const FNarrativeEvent& Fact, TArray<FBeliefBatch>& Batches)
{
	if (!Learning.bEnabled || !IsModeledChoice(Fact))
	{
		return;
	}

	TArray<FNarrativeRecipient> Perceivers = Fact.Recipients;
	if (Perceivers.IsEmpty())
	{
		// The participants alone.
		Perceivers.AddDefaulted_GetRef().Id = Fact.Target;
	}
	Perceivers.StableSort([](const FNarrativeRecipient& A, const FNarrativeRecipient& B) { return A.Id < B.Id; });

	for (const FNarrativeRecipient& Perceiver : Perceivers)
	{
		// Who heard only that something was said can't learn who would say it.
		if (Perceiver.Id == Fact.Instigator || !Perceiver.bPerceivedDoer)
		{
			continue;
		}

		FNarrativeMind* Mind = Minds.Find(Perceiver.Id);
		const FNarrativeEntityRecord* Self = Entities.Find(Perceiver.Id);
		const bool bListening = Mind && Self && Self->LifeState == ENarrativeLifeState::Alive;
		if (!bListening)
		{
			continue;
		}

		FObservedChoice Choice;
		TArray<FName> Cards;
		if (!SupposeOpportunity(Perceiver.Id, Fact.Instigator, Fact.Target, Choice.Opportunity, Cards))
		{
			continue;
		}

		// A line that moves no regard is worth remembering someone for only while there is room.
		if (!EnsureRelation(*Mind, Fact.Instigator, Tick, /*bRequired*/ false))
		{
			continue;
		}
		Reserved.Add(TPair<FNarrativeEntityId, FNarrativeEntityId>(Perceiver.Id, Fact.Instigator));

		Choice.Outcome = 0;
		if (Fact.Kind == ENarrativeEventKind::Line)
		{
			const int32 Said = Cards.Find(Fact.DefinitionId);
			Choice.Outcome = Said == INDEX_NONE ? Choice.Opportunity.GetUnknownOutcome() : Said + 1;
		}

		const bool bPlayers = Fact.Origin == ENarrativeOrigin::PlayerDirected || Fact.Selection == ENarrativeSelection::Offer;
		Choice.Lapse = bPlayers ? Mind->Sheet.PlayerLapse : Mind->Sheet.Lapse;
		Choice.Weight = Perceiver.EvidenceWeight * (bPlayers ? Learning.PlayerDirectedWeight : 1.0);
		Choice.bOffered = bPlayers;
		Choice.EventId = Fact.EventId;
		Choice.Label = Fact.Label;

		FBeliefBatch* Batch = Batches.FindByPredicate([&](const FBeliefBatch& Candidate)
		{
			return Candidate.Observer == Perceiver.Id && Candidate.Actor == Fact.Instigator;
		});
		if (!Batch)
		{
			Batch = &Batches.AddDefaulted_GetRef();
			Batch->Observer = Perceiver.Id;
			Batch->Actor = Fact.Instigator;
		}
		Batch->Choices.Add(MoveTemp(Choice));
	}
}

void FNarrativeCampaign::ApplyEvidence(int64 Tick, const FBeliefBatch& Batch)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FNarrativeCampaign::ApplyEvidence)

	FNarrativeMind& Mind = Minds.FindChecked(Batch.Observer);
	FNarrativeRelation* Relation = Mind.Relations.Find(Batch.Actor);
	if (!ensureMsgf(Relation, TEXT("A reserved relation %s -> %s vanished mid-batch."), *Batch.Observer.ToShortString(), *Batch.Actor.ToShortString()))
	{
		return;
	}

	AgeBelief(Mind, *Relation, Tick);
	TArray<double> Mean;
	TArray<double> Variance;
	ReadBelief(Batch.Observer, Batch.Actor, CatalogAxes, Mean, Variance);
	for (double& Value : Variance)
	{
		Value = FMath::Max(Value, MinVariance);
	}

	TArray<NarrativeLearning::FEvidence> Evidence;
	for (const FObservedChoice& Choice : Batch.Choices)
	{
		NarrativeLearning::FEvidence& Item = Evidence.AddDefaulted_GetRef();
		Item.Opportunity = &Choice.Opportunity;
		Item.Outcome = Choice.Outcome;
		Item.Weight = Choice.Weight;
		Item.Lapse = Choice.Lapse;
		Item.bOffered = Choice.bOffered;
	}

	const NarrativeLearning::FPosterior Posterior = NarrativeLearning::Observe(Mean, Variance, Evidence, Learning.Samples);
	if (Posterior.bFailed)
	{
		// The aged prior stands, and so does whatever the lines did to regard.
		++Stats.FailedUpdates;
		UE_LOG(LogNarrativeTrace, Warning, TEXT("[%lld] %s's belief about %s came out of an update with bad numbers; it keeps what it believed."),
			Tick, *Batch.Observer.ToShortString(), *Batch.Actor.ToShortString());
	}

	const bool bLearned = !Posterior.bFailed && Posterior.Stage > 0;
	if (bLearned)
	{
		++Stats.BeliefUpdates;
		Stats.SecondStages += Posterior.Stage == 2 ? 1 : 0;
		Relation->LastTouchedTick = Tick;
		for (int32 Index = 0; Index < CatalogAxes.Num(); ++Index)
		{
			const TSoftObjectPtr<UNarrativeBasisVector>& Axis = CatalogAxes.Axes[Index];
			if (!Relation->PriorMean.GetBasis().Contains(Axis))
			{
				Relation->PriorMean.SetCoordinate(Axis, static_cast<float>(Mean[Index]));
			}
			Relation->Mean.SetCoordinate(Axis, static_cast<float>(Posterior.Mean[Index]));
			Relation->Variance.SetCoordinate(Axis, static_cast<float>(Posterior.Variance[Index]));
		}
	}

	for (int32 Index = 0; Index < Batch.Choices.Num(); ++Index)
	{
		const FObservedChoice& Choice = Batch.Choices[Index];
		const NarrativeLearning::FPrediction& Predicted = Posterior.Predictions[Index];
		FNarrativePredictionRecord Record;
		Record.EventId = Choice.EventId;
		Record.Tick = Tick;
		Record.Actor = Batch.Actor;
		Record.Label = Choice.Label;
		Record.Probability = Predicted.Probability;
		Record.Surprise = Predicted.Surprise;
		Record.Entropy = Predicted.Entropy;
		Record.Weight = Choice.Weight;
		Record.bUnknown = Choice.Outcome == Choice.Opportunity.GetUnknownOutcome();
		Record.Stage = Posterior.Stage;
		Record.EffectiveSamples = Posterior.EffectiveSamples;
		Record.Coverage = Posterior.Coverage;
		++Stats.Predictions;

		const bool bTaught = bLearned && !Record.bUnknown && Choice.Weight > 0.0;
		Relation->Observations += bTaught ? 1 : 0;
		UE_LOG(LogNarrativeTrace, Verbose, TEXT("[%lld] %s hears %s: p %.4f, surprise %.2f against %.2f expected, weight %.2f%s; stage %d, %.0f effective samples, coverage %.2f"),
			Tick, *Batch.Observer.ToShortString(), *Choice.Label, Record.Probability, Record.Surprise, Record.Entropy, Record.Weight,
			Record.bUnknown ? TEXT(" (no account of it)") : TEXT(""), Record.Stage, Record.EffectiveSamples, Record.Coverage);

		Mind.RecentPredictions.Add(Record);
		const bool bMeaningful = !Record.bUnknown && !Posterior.bFailed;
		if (bMeaningful)
		{
			PredictionNotices.Add({Batch.Observer, Record});
		}
	}

	const int32 Excess = Mind.RecentPredictions.Num() - FNarrativeMind::MaxValuationRecords;
	if (Excess > 0)
	{
		Mind.RecentPredictions.RemoveAt(0, Excess);
	}
}

void FNarrativeCampaign::AgeBelief(const FNarrativeMind& Mind, FNarrativeRelation& Relation, int64 Tick) const
{
	const int64 Elapsed = Tick - Relation.BeliefTick;
	Relation.BeliefTick = FMath::Max(Relation.BeliefTick, Tick);
	if (Elapsed <= 0 || Mind.Sheet.BeliefDrift <= 0.f)
	{
		return;
	}

	const double Cap = FMath::Square(static_cast<double>(Mind.Sheet.PriorSpread));
	const double Seconds = NarrativeTime::ToSeconds(Elapsed);
	for (int32 Index = 0; Index < Relation.Variance.Num(); ++Index)
	{
		Relation.Variance[Index] = static_cast<float>(NarrativeLearning::AgeVariance(Relation.Variance[Index], Mind.Sheet.BeliefDrift, Seconds, Cap));
	}
}
