#include "NarrativeLearning.h"

#include "NarrativeRng.h"

namespace NarrativeLearning
{
	namespace
	{
		constexpr double MinSigma = 1e-3;
		constexpr double MinWeight = 1e-300;

		/* Lower-triangular L with L Lᵀ = A, row by row. False when A isn't positive definite. */
		bool Cholesky(const TArray<double>& A, int32 N, TArray<double>& OutL)
		{
			OutL.Init(0.0, N * N);
			for (int32 Row = 0; Row < N; ++Row)
			{
				for (int32 Column = 0; Column <= Row; ++Column)
				{
					double Sum = A[Row * N + Column];
					for (int32 K = 0; K < Column; ++K)
					{
						Sum -= OutL[Row * N + K] * OutL[Column * N + K];
					}

					if (Row != Column)
					{
						OutL[Row * N + Column] = Sum / OutL[Column * N + Column];
						continue;
					}

					if (Sum <= 0.0)
					{
						return false;
					}

					OutL[Row * N + Row] = FMath::Sqrt(Sum);
				}
			}

			return true;
		}

		TArray<double> BuildTable(int32 NumAxes, int32 NumSamples)
		{
			const int32 Half = NumSamples / 2;
			NarrativeRng::FKey Key;
			Key.Seed = TableSeed;
			Key.Purpose = ENarrativeRngPurpose::Sample;
			Key.Index = static_cast<uint64>(NumAxes);

			TArray<double> Table;
			Table.SetNumUninitialized(NumSamples * NumAxes);
			for (int32 Index = 0; Index < Half * NumAxes; ++Index)
			{
				Table[Index] = Key.Normal(static_cast<uint64>(Index));
			}

			TArray<double> Covariance;
			Covariance.Init(0.0, NumAxes * NumAxes);
			for (int32 Row = 0; Row < Half; ++Row)
			{
				for (int32 A = 0; A < NumAxes; ++A)
				{
					for (int32 B = 0; B < NumAxes; ++B)
					{
						Covariance[A * NumAxes + B] += Table[Row * NumAxes + A] * Table[Row * NumAxes + B] / Half;
					}
				}
			}

			TArray<double> Factor;
			const bool bWhitened = Cholesky(Covariance, NumAxes, Factor);
			check(bWhitened);

			// z <- L⁻¹ z by forward substitution, then its mirror image.
			for (int32 Row = 0; Row < Half; ++Row)
			{
				double* Z = &Table[Row * NumAxes];
				double* Mirror = &Table[(Half + Row) * NumAxes];
				for (int32 A = 0; A < NumAxes; ++A)
				{
					double Sum = Z[A];
					for (int32 B = 0; B < A; ++B)
					{
						Sum -= Factor[A * NumAxes + B] * Z[B];
					}
					Z[A] = Sum / Factor[A * NumAxes + A];
					Mirror[A] = -Z[A];
				}
			}

			return Table;
		}

		/* An opportunity compiled once per update: what every sample would recompute. */
		struct FCompiled
		{
			explicit FCompiled(const FOpportunity& In) : Opportunity(In)
			{
				LogFloor = In.ReachFloor > 0.0 ? FMath::Loge(In.ReachFloor) : -TNumericLimits<double>::Max();
				SilenceWeight = FMath::Exp(In.SilenceUtility);
				FamilySize.Init(0, In.NumFamilies);
				FamilyWordings.SetNum(In.NumFamilies);
				for (const FWording& Wording : In.Wordings)
				{
					InverseSquareSigma.Add(1.0 / FMath::Square(FMath::Max(Wording.Sigma, MinSigma)));
					++FamilySize[Wording.Family];
					FamilyWordings[Wording.Family].Add(InverseSquareSigma.Num() - 1);
				}
				FamilySign = SignFamilies(In);
				Weights.SetNumUninitialized(In.Wordings.Num());
				Utilities.SetNumUninitialized(In.Wordings.Num());
				FamilyReached.SetNumUninitialized(In.NumFamilies);
			}

			/* P(outcome | x), silence first and unknown last. */
			void Evaluate(const double* X, double Lapse, bool bOffered, TArray<double>& Out)
			{
				const double Total = Weigh(X);
				Out.SetNumUninitialized(Opportunity.NumOutcomes());
				if (bOffered)
				{
					ExplainPick(Total, Out);
				}
				else
				{
					ExplainChoice(Total, Out);
				}

				// What the rule doesn't explain, spread evenly over ideas, silence and unknown.
				const double Unexplained = Lapse / (Opportunity.NumFamilies + 2);
				Out[0] = (1.0 - Lapse) * Out[0] + Unexplained;
				for (int32 Index = 0; Index < Opportunity.Wordings.Num(); ++Index)
				{
					Out[Index + 1] = (1.0 - Lapse) * Out[Index + 1] + Unexplained / FamilySize[Opportunity.Wordings[Index].Family];
				}
				Out.Last() = (1.0 - Lapse) * Out.Last() + Unexplained;
			}

		private:
			/* A family whose every wording has one sign can hold that sign's reserved slot; a mixed one never does. */
			static TArray<int32> SignFamilies(const FOpportunity& In)
			{
				TArray<int32> Signs;
				Signs.Init(MAX_int32, In.NumFamilies);
				for (const FWording& Wording : In.Wordings)
				{
					int32& Sign = Signs[Wording.Family];
					const bool bFirst = Sign == MAX_int32;
					const bool bAgrees = bFirst || Sign == Wording.Sign;
					Sign = bAgrees ? Wording.Sign : 0;
				}
				return Signs;
			}

			/* Each wording's share of its family's mean weight, into Weights. Returns what everything weighs, silence included. */
			double Weigh(const double* X)
			{
				const int32 NumWordings = Opportunity.Wordings.Num();
				for (int32& Reached : FamilyReached)
				{
					Reached = 0;
				}

				for (int32 Index = 0; Index < NumWordings; ++Index)
				{
					const FWording& Wording = Opportunity.Wordings[Index];
					double SquareDistance = 0.0;
					for (int32 Axis = 0; Axis < Wording.Axes.Num(); ++Axis)
					{
						SquareDistance += FMath::Square(X[Wording.Axes[Axis]] - Wording.Location[Axis]);
					}

					// Out of the actor's reach, it is never said (MD8).
					const double Resonance = -SquareDistance * InverseSquareSigma[Index];
					const bool bInReach = Resonance >= LogFloor;
					Utilities[Index] = Resonance + Wording.Bias;
					Weights[Index] = bInReach ? FMath::Exp(Utilities[Index]) : 0.0;
					FamilyReached[Wording.Family] += bInReach ? 1 : 0;
				}

				// A family weighs the mean of its wordings in reach, so each wording's own share is its weight over their number.
				double Total = SilenceWeight;
				for (int32 Index = 0; Index < NumWordings; ++Index)
				{
					const int32 Reached = FamilyReached[Opportunity.Wordings[Index].Family];
					if (Reached > 0)
					{
						Weights[Index] /= Reached;
						Total += Weights[Index];
					}
				}

				return Total;
			}

			/* The actor's own choice (NarrativeChoice::Reply). */
			void ExplainChoice(double Total, TArray<double>& Out) const
			{
				Out[0] = SilenceWeight / Total;
				for (int32 Index = 0; Index < Weights.Num(); ++Index)
				{
					Out[Index + 1] = Weights[Index] / Total;
				}
				Out.Last() = 0.0;
			}

			/* Each family's likeliest wording, in reach or not. */
			void FindFavourites()
			{
				Favourite.Init(INDEX_NONE, Opportunity.NumFamilies);
				for (int32 Index = 0; Index < Utilities.Num(); ++Index)
				{
					int32& Best = Favourite[Opportunity.Wordings[Index].Family];
					if (Best == INDEX_NONE || Utilities[Index] > Utilities[Best])
					{
						Best = Index;
					}
				}
			}

			/*
			 * What a family is worth to a reserved slot, which the dealer fills in reach or not: the log of its mean weight,
			 * over all its wordings when none is in reach.
			 */
			double ScoreForReserve(int32 Family) const
			{
				if (FamilyReached[Family] > 0)
				{
					return FMath::Loge(FamilyWeight[Family]);
				}

				// Relative to the favourite, so a family far out of reach still compares.
				const double Top = Utilities[Favourite[Family]];
				double Sum = 0.0;
				for (const int32 Index : FamilyWordings[Family])
				{
					Sum += FMath::Exp(Utilities[Index] - Top);
				}
				return Top + FMath::Loge(Sum / FamilyWordings[Family].Num());
			}

			/* The best family of Sign fills its reserved slot; its draw is then no longer open. */
			void ReserveSlot(int32 Sign)
			{
				int32 Best = INDEX_NONE;
				double BestScore = 0.0;
				for (int32 Family = 0; Family < FamilySign.Num(); ++Family)
				{
					if (FamilySign[Family] != Sign)
					{
						continue;
					}

					// A mean is never above its largest term, so most families are out without scoring them.
					const bool bMayWin = Best == INDEX_NONE || Utilities[Favourite[Family]] > BestScore;
					if (!bMayWin)
					{
						continue;
					}

					const double Score = ScoreForReserve(Family);
					if (Best == INDEX_NONE || Score > BestScore)
					{
						Best = Family;
						BestScore = Score;
					}
				}

				if (Best != INDEX_NONE)
				{
					Shown[Best] = 1.0;
				}
			}

			/*
			 * A pick from the Offer: the chance the hand showed the idea, times an even pick among its cards and silence. The
			 * two open slots draw without replacement, so an idea of draw share q is shown with q + sum_j q_j q / (1 - q_j).
			 */
			void ExplainPick(double Total, TArray<double>& Out)
			{
				FamilyWeight.Init(0.0, Opportunity.NumFamilies);
				Shown.Init(0.0, Opportunity.NumFamilies);
				for (int32 Index = 0; Index < Weights.Num(); ++Index)
				{
					FamilyWeight[Opportunity.Wordings[Index].Family] += Weights[Index];
				}
				FindFavourites();
				ReserveSlot(1);
				ReserveSlot(-1);

				DrawShare = FamilyWeight;
				double Open = 0.0;
				for (int32 Family = 0; Family < DrawShare.Num(); ++Family)
				{
					// A draw must beat silence, and a reserved idea is out of the pool.
					const bool bDrawable = Shown[Family] <= 0.0 && FamilyWeight[Family] > SilenceWeight;
					DrawShare[Family] = bDrawable ? FamilyWeight[Family] : 0.0;
					Open += DrawShare[Family];
				}

				double SecondDraw = 0.0;
				for (double& Share : DrawShare)
				{
					Share = Open > 0.0 ? Share / Open : 0.0;
					SecondDraw += Share / FMath::Max(1.0 - Share, 1e-9);
				}
				for (int32 Family = 0; Family < DrawShare.Num(); ++Family)
				{
					const double Share = DrawShare[Family];
					const double AfterAnother = SecondDraw - Share / FMath::Max(1.0 - Share, 1e-9);
					Shown[Family] += FMath::Min(Share + Share * AfterAnother, 1.0);
				}

				constexpr double EvenPick = 1.0 / (OfferHandSize + 1);
				Out[0] = EvenPick;
				double Explained = EvenPick;
				for (int32 Index = 0; Index < Weights.Num(); ++Index)
				{
					const int32 Family = Opportunity.Wordings[Index].Family;
					double Within = Favourite[Family] == Index ? 1.0 : 0.0;
					if (FamilyWeight[Family] > 0.0)
					{
						Within = Weights[Index] / FamilyWeight[Family];
					}
					Out[Index + 1] = EvenPick * Shown[Family] * Within;
					Explained += Out[Index + 1];
				}
				// A short hand leaves some picks unaccounted for.
				Out.Last() = FMath::Max(0.0, 1.0 - Explained);
			}

			const FOpportunity& Opportunity;
			double LogFloor = 0.0;
			double SilenceWeight = 0.0;
			TArray<double> InverseSquareSigma;
			TArray<int32> FamilySize;
			TArray<TArray<int32>> FamilyWordings;
			TArray<double> Weights;
			TArray<double> Utilities;
			TArray<int32> FamilyReached;
			TArray<int32> FamilySign;
			TArray<double> FamilyWeight;
			TArray<int32> Favourite;
			TArray<double> DrawShare;
			TArray<double> Shown;
		};

		/* The observed card's kernel K^(ω) on every axis: what the coverage check integrates and the proposal leans on. */
		struct FKernel
		{
			TArray<double> Location;
			TArray<double> Precision;
		};

		FKernel MakeKernel(const FEvidence& Evidence, int32 NumAxes)
		{
			FKernel Kernel;
			Kernel.Location.Init(0.0, NumAxes);
			Kernel.Precision.Init(0.0, NumAxes);
			const FWording& Wording = Evidence.Opportunity->Wordings[Evidence.Outcome - 1];
			const double Precision = Evidence.Weight / FMath::Square(FMath::Max(Wording.Sigma, MinSigma));
			for (int32 Index = 0; Index < Wording.Axes.Num(); ++Index)
			{
				Kernel.Location[Wording.Axes[Index]] = Wording.Location[Index];
				Kernel.Precision[Wording.Axes[Index]] = Precision;
			}
			return Kernel;
		}

		/* The kernel's sampled mean over its closed form under the prior. */
		double CheckCoverage(const FKernel& Kernel, TConstArrayView<double> Mean, TConstArrayView<double> Variance, const TArray<double>& Points)
		{
			const int32 NumAxes = Mean.Num();
			const int32 NumSamples = Points.Num() / NumAxes;
			double Sampled = 0.0;
			for (int32 Row = 0; Row < NumSamples; ++Row)
			{
				double Exponent = 0.0;
				for (int32 Axis = 0; Axis < NumAxes; ++Axis)
				{
					Exponent += Kernel.Precision[Axis] * FMath::Square(Points[Row * NumAxes + Axis] - Kernel.Location[Axis]);
				}
				Sampled += FMath::Exp(-Exponent) / NumSamples;
			}

			double LogExact = 0.0;
			for (int32 Axis = 0; Axis < NumAxes; ++Axis)
			{
				const double Spread = 1.0 + 2.0 * Kernel.Precision[Axis] * Variance[Axis];
				LogExact -= 0.5 * FMath::Loge(Spread) + Kernel.Precision[Axis] * FMath::Square(Mean[Axis] - Kernel.Location[Axis]) / Spread;
			}

			const double LogRatio = FMath::Loge(FMath::Max(Sampled, MinWeight)) - LogExact;
			return FMath::Exp(FMath::Clamp(LogRatio, -700.0, 700.0));
		}

		/* Weights from logs, summing to 1. The effective sample count is their return. */
		double Normalize(const TArray<double>& LogWeights, TArray<double>& OutWeights)
		{
			const double Largest = FMath::Max(LogWeights);
			double Sum = 0.0;
			OutWeights.SetNumUninitialized(LogWeights.Num());
			for (int32 Index = 0; Index < LogWeights.Num(); ++Index)
			{
				OutWeights[Index] = FMath::Exp(LogWeights[Index] - Largest);
				Sum += OutWeights[Index];
			}

			double SumOfSquares = 0.0;
			for (double& Weight : OutWeights)
			{
				Weight /= Sum;
				SumOfSquares += FMath::Square(Weight);
			}

			return 1.0 / SumOfSquares;
		}

		void Moments(const TArray<double>& Points, const TArray<double>& Weights, int32 NumAxes, TArray<double>& OutMean, TArray<double>& OutVariance)
		{
			OutMean.Init(0.0, NumAxes);
			OutVariance.Init(0.0, NumAxes);
			for (int32 Row = 0; Row < Weights.Num(); ++Row)
			{
				for (int32 Axis = 0; Axis < NumAxes; ++Axis)
				{
					OutMean[Axis] += Weights[Row] * Points[Row * NumAxes + Axis];
				}
			}

			for (int32 Row = 0; Row < Weights.Num(); ++Row)
			{
				for (int32 Axis = 0; Axis < NumAxes; ++Axis)
				{
					OutVariance[Axis] += Weights[Row] * FMath::Square(Points[Row * NumAxes + Axis] - OutMean[Axis]);
				}
			}
		}

		void Place(TConstArrayView<double> Mean, TConstArrayView<double> Variance, const TArray<double>& Normals, TArray<double>& OutPoints)
		{
			const int32 NumAxes = Mean.Num();
			TArray<double> Deviation;
			for (const double Value : Variance)
			{
				Deviation.Add(FMath::Sqrt(Value));
			}

			for (int32 Index = 0; Index < Normals.Num(); ++Index)
			{
				const int32 Axis = Index % NumAxes;
				OutPoints.Add(Mean[Axis] + Normals[Index] * Deviation[Axis]);
			}
		}

		/* ln N(x; Mean, Variance), without the 2π that every density here shares. */
		double LogDensity(const double* X, TConstArrayView<double> Mean, TConstArrayView<double> Variance)
		{
			double Sum = 0.0;
			for (int32 Axis = 0; Axis < Mean.Num(); ++Axis)
			{
				Sum += FMath::Square(X[Axis] - Mean[Axis]) / Variance[Axis] + FMath::Loge(Variance[Axis]);
			}
			return -0.5 * Sum;
		}

		double LogAddExp(double A, double B)
		{
			const double Larger = FMath::Max(A, B);
			const double Smaller = FMath::Min(A, B);
			return Larger + FMath::Loge(1.0 + FMath::Exp(Smaller - Larger));
		}

		/* Whether anything can be learned from it: known, and with weight. */
		bool IsInformative(const FEvidence& Evidence)
		{
			const bool bKnown = Evidence.Outcome != Evidence.Opportunity->GetUnknownOutcome();
			return bKnown && Evidence.Weight > 0.0;
		}

		bool IsUsable(TConstArrayView<double> Mean, TConstArrayView<double> Variance)
		{
			for (int32 Axis = 0; Axis < Mean.Num(); ++Axis)
			{
				const bool bFinite = FMath::IsFinite(Mean[Axis]) && FMath::IsFinite(Variance[Axis]);
				if (!bFinite || Variance[Axis] <= 0.0)
				{
					return false;
				}
			}
			return true;
		}

		FPosterior& Fail(FPosterior& Out, TConstArrayView<double> Mean, TConstArrayView<double> Variance)
		{
			Out.Mean = Mean;
			Out.Variance = Variance;
			Out.bFailed = true;
			return Out;
		}
	}

	const TArray<double>& GetTable(int32 NumAxes, int32 NumSamples)
	{
		check(IsInGameThread());
		static TMap<FIntPoint, TUniquePtr<TArray<double>>> Tables;
		TUniquePtr<TArray<double>>& Table = Tables.FindOrAdd(FIntPoint(NumAxes, NumSamples));
		if (!Table)
		{
			Table = MakeUnique<TArray<double>>(BuildTable(NumAxes, NumSamples));
		}
		return *Table;
	}

	void OutcomeProbabilities(const FOpportunity& Opportunity, TConstArrayView<double> X, double Lapse, bool bOffered, TArray<double>& OutProbabilities)
	{
		FCompiled Compiled(Opportunity);
		Compiled.Evaluate(X.GetData(), Lapse, bOffered, OutProbabilities);
	}

	FPosterior Observe(TConstArrayView<double> Mean, TConstArrayView<double> Variance, TConstArrayView<FEvidence> Evidence, int32 NumSamples)
	{
		const int32 NumAxes = Mean.Num();
		FPosterior Out;
		Out.Mean = Mean;
		Out.Variance = Variance;
		Out.EffectiveSamples = NumSamples;
		if (NumAxes == 0 || Variance.Num() != NumAxes || !IsUsable(Mean, Variance))
		{
			Out.Predictions.SetNum(Evidence.Num());
			return Fail(Out, Mean, Variance);
		}

		TArray<double> Points;
		Points.Reserve(NumSamples * NumAxes);
		Place(Mean, Variance, GetTable(NumAxes, NumSamples), Points);

		// Predict each choice from the prior, and weigh every sample by how well it explains what happened.
		TArray<FCompiled> Compiled;
		for (const FEvidence& Item : Evidence)
		{
			Compiled.Emplace(*Item.Opportunity);
		}

		TArray<double> LogWeights;
		LogWeights.Init(0.0, NumSamples);
		TArray<double> Probabilities;
		bool bAnyInformative = false;
		for (int32 Item = 0; Item < Evidence.Num(); ++Item)
		{
			const FEvidence& Observed = Evidence[Item];
			const bool bInformative = IsInformative(Observed);
			bAnyInformative |= bInformative;

			TArray<double> Average;
			Average.Init(0.0, Observed.Opportunity->NumOutcomes());
			for (int32 Row = 0; Row < NumSamples; ++Row)
			{
				Compiled[Item].Evaluate(&Points[Row * NumAxes], Observed.Lapse, Observed.bOffered, Probabilities);
				for (int32 Outcome = 0; Outcome < Average.Num(); ++Outcome)
				{
					Average[Outcome] += Probabilities[Outcome] / NumSamples;
				}
				if (bInformative)
				{
					LogWeights[Row] += Observed.Weight * FMath::Loge(FMath::Max(Probabilities[Observed.Outcome], MinWeight));
				}
			}

			FPrediction& Prediction = Out.Predictions.AddDefaulted_GetRef();
			Prediction.Probability = Average[Observed.Outcome];
			Prediction.Surprise = -FMath::Loge(FMath::Max(Prediction.Probability, MinWeight));
			for (const double Probability : Average)
			{
				if (Probability > 0.0)
				{
					Prediction.Entropy -= Probability * FMath::Loge(Probability);
				}
			}
		}

		if (!bAnyInformative)
		{
			return Out;
		}

		TArray<double> Weights;
		Out.Stage = 1;
		Out.EffectiveSamples = Normalize(LogWeights, Weights);

		TArray<FKernel> Kernels;
		for (const FEvidence& Observed : Evidence)
		{
			const bool bSaidSomething = IsInformative(Observed) && Observed.Outcome > 0;
			if (!bSaidSomething)
			{
				continue;
			}

			const FKernel& Kernel = Kernels.Add_GetRef(MakeKernel(Observed, NumAxes));
			const double Coverage = CheckCoverage(Kernel, Mean, Variance, Points);
			if (FMath::Abs(FMath::Loge(Coverage)) > FMath::Abs(FMath::Loge(Out.Coverage)))
			{
				Out.Coverage = Coverage;
			}
		}

		const bool bFewSamples = Out.EffectiveSamples < EffectiveSampleFloor * NumSamples;
		const bool bMissedEvidence = FMath::Abs(Out.Coverage - 1.0) > ReachTolerance;
		if (bFewSamples || bMissedEvidence)
		{
			// The defensive proposal: half from the belief, half from where the belief and the observed cards meet.
			Out.Stage = 2;
			TArray<double> ProposalMean;
			TArray<double> ProposalVariance;
			if (Kernels.IsEmpty())
			{
				Moments(Points, Weights, NumAxes, ProposalMean, ProposalVariance);
			}
			else
			{
				for (int32 Axis = 0; Axis < NumAxes; ++Axis)
				{
					double Precision = 1.0 / Variance[Axis];
					double Pull = Mean[Axis] / Variance[Axis];
					for (const FKernel& Kernel : Kernels)
					{
						Precision += 2.0 * Kernel.Precision[Axis];
						Pull += 2.0 * Kernel.Precision[Axis] * Kernel.Location[Axis];
					}
					ProposalMean.Add(Pull / Precision);
					ProposalVariance.Add(1.0 / Precision);
				}
			}
			for (double& Value : ProposalVariance)
			{
				Value = ProposalWidening * Value + 1e-9;
			}

			const TArray<double>& HalfTable = GetTable(NumAxes, NumSamples / 2);
			Points.Reset();
			Place(Mean, Variance, HalfTable, Points);
			Place(ProposalMean, ProposalVariance, HalfTable, Points);
			for (int32 Row = 0; Row < NumSamples; ++Row)
			{
				const double* X = &Points[Row * NumAxes];
				const double Prior = LogDensity(X, Mean, Variance);
				const double Proposal = LogDensity(X, ProposalMean, ProposalVariance);
				LogWeights[Row] = Prior - (LogAddExp(Prior, Proposal) - FMath::Loge(2.0));
				for (int32 Item = 0; Item < Evidence.Num(); ++Item)
				{
					const FEvidence& Observed = Evidence[Item];
					if (!IsInformative(Observed))
					{
						continue;
					}
					Compiled[Item].Evaluate(X, Observed.Lapse, Observed.bOffered, Probabilities);
					LogWeights[Row] += Observed.Weight * FMath::Loge(FMath::Max(Probabilities[Observed.Outcome], MinWeight));
				}
			}
			Out.EffectiveSamples = Normalize(LogWeights, Weights);
		}

		TArray<double> NewMean;
		TArray<double> NewVariance;
		Moments(Points, Weights, NumAxes, NewMean, NewVariance);

		// What sampling noise the moments carry widens them; exactly 1 for even weights.
		const double Inflation = 1.0 + NumAxes * (1.0 / Out.EffectiveSamples - 1.0 / NumSamples);
		for (double& Value : NewVariance)
		{
			Value *= Inflation;
		}
		const double Floor = FMath::Max(1e-9 * FMath::Max(NewVariance), 1e-12);
		for (double& Value : NewVariance)
		{
			Value = FMath::Max(Value, Floor);
		}

		if (!IsUsable(NewMean, NewVariance))
		{
			return Fail(Out, Mean, Variance);
		}

		Out.Mean = MoveTemp(NewMean);
		Out.Variance = MoveTemp(NewVariance);
		return Out;
	}

	double AgeVariance(double Variance, double Drift, double Seconds, double Cap)
	{
		const double Aged = FMath::Min(Variance + Drift * FMath::Max(0.0, Seconds), Cap);
		return FMath::Max(Variance, Aged);
	}
}
