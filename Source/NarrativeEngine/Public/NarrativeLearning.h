#pragma once

#include "CoreMinimal.h"

/**
 * Belief updating (spec §4.3; TDD Patterns 12, 14, 15), ported from Docs/NarrativeHeuristics/learning.py: an
 * assumed-density filter by importance sampling over a fixed table of normals. An observer who hears an actor say
 * something asks how likely that was from each place the actor might stand, by the choice rule the actor itself runs
 * (NarrativeChoice::Reply), and moves its belief to match. Beliefs are diagonal Gaussians.
 *
 * Pure numerics over plain arrays. DungeonBreak.Narrative.Learning.Parity replays the reference's cases through it.
 */
namespace NarrativeLearning
{
	/** The sample table's recipe. A change to it is a new version, with new fixtures. */
	constexpr int32 TableVersion = 1;
	constexpr uint64 TableSeed = 20261230;
	constexpr int32 DefaultSamples = 1024;

	/** Below this share of effective samples, or with the coverage check off by more than ReachTolerance, the second stage resamples. */
	constexpr double EffectiveSampleFloor = 1.0 / 8.0;
	constexpr double ReachTolerance = 0.25;
	constexpr double ProposalWidening = 2.25;

	/** The cards an Offer deals, two of them reserved: the best warming idea and the best provoking one (Pattern 10). */
	constexpr int32 OfferHandSize = 4;

	/** One thing the actor could have said, as the observer supposes it. */
	struct FWording
	{
		/** Its idea, 0..FOpportunity::NumFamilies-1. */
		int32 Family = 0;

		/** The card's mask, as indices into the belief's axes, and its location on them. */
		TArray<int32> Axes;
		TArray<double> Location;

		double Sigma = 1.0;

		/** Every term of its utility that doesn't depend on where the actor stands: relevance to the addressee, and stance. */
		double Bias = 0.0;

		/** +1 for a warming card, -1 for a provoking one, 0 for one that is no deed: which of the Offer's reserved slots it can hold. */
		int32 Sign = 0;
	};

	/** What the actor chose from, by what anyone could know of it. Silence is always among it. */
	struct NARRATIVEENGINE_API FOpportunity
	{
		TArray<FWording> Wordings;
		int32 NumFamilies = 0;
		double SilenceUtility = -3.0;
		double ReachFloor = 0.1;

		/** Outcomes: 0 is silence, 1 + i wording i, and the last one something the observer has no account of. */
		int32 GetUnknownOutcome() const { return Wordings.Num() + 1; }
		int32 NumOutcomes() const { return Wordings.Num() + 2; }
	};

	/** One observed choice. */
	struct FEvidence
	{
		const FOpportunity* Opportunity = nullptr;
		int32 Outcome = 0;

		/** ω: how much of the evidence counts. 0 predicts and measures surprise, and teaches nothing. */
		double Weight = 1.0;

		/** ε: the share of choices the rule doesn't explain, spread over ideas, silence and unknown. */
		double Lapse = 0.02;

		/**
		 * Picked from a dealt hand rather than chosen freely: the player's pick. The rule then explains only which cards the
		 * hand showed, and any of them, or silence, was as likely to be picked (M10).
		 */
		bool bOffered = false;
	};

	/** What the observer expected of one choice, before learning from it (Pattern 14). */
	struct FPrediction
	{
		/** The belief-averaged probability of what happened. */
		double Probability = 0.0;

		/** S = -ln Probability, and H, the prediction's own entropy: how much surprise was to be expected. */
		double Surprise = 0.0;
		double Entropy = 0.0;

		/** ΔS = S - H. */
		double GetCenteredSurprise() const { return Surprise - Entropy; }
	};

	struct FPosterior
	{
		TArray<double> Mean;
		TArray<double> Variance;

		/** Parallel to the evidence. */
		TArray<FPrediction> Predictions;

		/** 0: nothing to learn from, the prior is returned. 1: sampled from the prior. 2: resampled from the defensive proposal. */
		int32 Stage = 0;
		double EffectiveSamples = 0.0;

		/** Sampled over exact mean reach of the observed card: 1 when the samples visited where the evidence lives. */
		double Coverage = 1.0;

		/** The numbers weren't finite: Mean and Variance are the prior's. */
		bool bFailed = false;
	};

	/** NumSamples x NumAxes antithetic standard normals, row by row, with sample mean 0 and covariance I. Built once per size. Game thread. */
	NARRATIVEENGINE_API const TArray<double>& GetTable(int32 NumAxes, int32 NumSamples);

	/** P(Outcome | x) under the choice rule, or the offer model, with a lapse; X on the belief's axes. */
	NARRATIVEENGINE_API void OutcomeProbabilities(const FOpportunity& Opportunity, TConstArrayView<double> X, double Lapse, bool bOffered, TArray<double>& OutProbabilities);

	/**
	 * Everything observed of one actor in one tick and causal layer, as a single product: the order of independent
	 * evidence doesn't matter (M07). Each prediction is made from the prior, before any of it is learned.
	 */
	NARRATIVEENGINE_API FPosterior Observe(TConstArrayView<double> Mean, TConstArrayView<double> Variance, TConstArrayView<FEvidence> Evidence,
		int32 NumSamples = DefaultSamples);

	/** An old belief grows less sure by Drift variance per second, up to Cap and never below what it was. */
	NARRATIVEENGINE_API double AgeVariance(double Variance, double Drift, double Seconds, double Cap);
}
