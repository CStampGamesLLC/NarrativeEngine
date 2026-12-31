// Copyright Timeless Way Interactive, LLC. All Rights Reserved.

#include "NarrativeSubmission.h"

#include "NarrativeCampaign.h"
#include "NarrativeClock.h"

const TCHAR* LexToString(ENarrativeSubmissionEnd End)
{
	switch (End)
	{
	case ENarrativeSubmissionEnd::None: return TEXT("None");
	case ENarrativeSubmissionEnd::Spared: return TEXT("Spared");
	case ENarrativeSubmissionEnd::Finished: return TEXT("Finished");
	case ENarrativeSubmissionEnd::Recovered: return TEXT("Recovered");
	default: return TEXT("?");
	}
}

uint64 FNarrativeSubmission::GetValuationUnitId() const
{
	return FNarrativeEvent::MakeActivationUnitId(static_cast<uint8>(ENarrativeProducer::Combat), SubmissionId);
}

const FNarrativeSubmission* FNarrativeCampaign::FindSubmission(const FNarrativeEntityId& Loser) const
{
	return Submissions.Find(Loser);
}

bool FNarrativeCampaign::Protects(const FNarrativeSubmission& Mercy, const FNarrativeEntityId& A, const FNarrativeEntityId& B) const
{
	if (Mercy.Loser != A && Mercy.Loser != B)
	{
		return false;
	}

	const FNarrativeEntityId& Other = Mercy.Loser == A ? B : A;
	return Mercy.Victor == Other || AreCoMembers(Mercy.Victor, Other);
}

const FNarrativeSubmission* FNarrativeCampaign::FindMercy(const FNarrativeEntityId& A, const FNarrativeEntityId& B) const
{
	const int32 Latest = Mercies.FindLastByPredicate([this, &A, &B](const FNarrativeSubmission& Mercy) { return Protects(Mercy, A, B); });
	return Latest != INDEX_NONE ? &Mercies[Latest] : nullptr;
}

bool FNarrativeCampaign::IsMercyBetween(const FNarrativeEntityId& A, const FNarrativeEntityId& B) const
{
	return FindMercy(A, B) != nullptr;
}

void FNarrativeCampaign::BreakMercyBetween(const FNarrativeEntityId& A, const FNarrativeEntityId& B)
{
	Mercies.RemoveAll([this, &A, &B](const FNarrativeSubmission& Mercy) { return Protects(Mercy, A, B); });
}

bool FNarrativeCampaign::Submit(const FNarrativeEntityId& Loser, const FNarrativeEntityId& Victor)
{
	const FNarrativeEntityRecord* LoserRecord = Entities.Find(Loser);
	const FNarrativeEntityRecord* VictorRecord = Entities.Find(Victor);
	const bool bTwoLiving = LoserRecord && VictorRecord && LoserRecord->LifeState == ENarrativeLifeState::Alive && VictorRecord->LifeState == ENarrativeLifeState::Alive;
	if (!bTwoLiving || Loser == Victor || FindSubmission(Loser))
	{
		return false;
	}

	FNarrativeSubmission Submission;
	Submission.Loser = Loser;
	Submission.Victor = Victor;
	Submission.SubmissionId = AllocateActivationId();
	Submission.StartTick = Clock.GetHorizon();
	Submissions.Add(Loser, Submission);
	SubmissionNotices.Add({Submission, true});
	UE_LOG(LogNarrativeTrace, Log, TEXT("[%lld] %s submits to %s."), Submission.StartTick, *Loser.ToShortString(), *Victor.ToShortString());
	if (!bPumping)
	{
		FlushNotifications();
	}
	return true;
}

bool FNarrativeCampaign::EndSubmission(const FNarrativeEntityId& Loser, ENarrativeSubmissionEnd End)
{
	if (End == ENarrativeSubmissionEnd::None || !Submissions.Contains(Loser))
	{
		return false;
	}

	FNarrativeSubmission Submission = Submissions.FindAndRemoveChecked(Loser);
	Submission.End = End;
	if (End == ENarrativeSubmissionEnd::Spared)
	{
		// Spared by the same victor before: the new mercy stands for both.
		Mercies.RemoveAll([&Submission](const FNarrativeSubmission& Mercy) { return Mercy.Loser == Submission.Loser && Mercy.Victor == Submission.Victor; });
		Mercies.Add(Submission);
	}
	SubmissionNotices.Add({Submission, false});
	UE_LOG(LogNarrativeTrace, Log, TEXT("[%lld] %s's submission to %s ends: %s."), Clock.GetHorizon(), *Loser.ToShortString(),
		*Submission.Victor.ToShortString(), LexToString(End));
	if (!bPumping)
	{
		FlushNotifications();
	}
	return true;
}
