#include "NarrativeSpaceNavigation.h"

#include "AssetRegistry/AssetData.h"
#include "Framework/Docking/TabManager.h"
#include "NarrativeCoreData.h"
#include "NarrativeSpaceSearch.h"
#include "SNarrativeSpaceEditor.h"
#include "Styling/AppStyle.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "NarrativeSpaceNavigation"

namespace NarrativeSpaceNavigation
{
	namespace
	{
		const FName TabId(TEXT("NarrativeSpace"));

		/** The open (or newly opened) Narrative Space editor. */
		TSharedPtr<SNarrativeSpaceEditor> RaiseEditor()
		{
			const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(TabId);
			if (!Tab.IsValid())
			{
				return nullptr;
			}
			// The tab's content is the editor itself (see the spawner in NarrativeEngineEditor.cpp).
			const TSharedRef<SWidget> Content = Tab->GetContent();
			return Content->GetType() == TEXT("SNarrativeSpaceEditor") ? StaticCastSharedRef<SNarrativeSpaceEditor>(Content) : TSharedPtr<SNarrativeSpaceEditor>();
		}
	}

	bool CanShow(const UObject* Asset)
	{
		const UNarrativeDataAsset* Narrative = Cast<UNarrativeDataAsset>(Asset);
		return Narrative && NarrativeSpaceSearch::PlacementVector(*Narrative, NAME_None) != nullptr;
	}

	bool Show(UObject* Asset)
	{
		UNarrativeDataAsset* Narrative = Cast<UNarrativeDataAsset>(Asset);
		const TSharedPtr<SNarrativeSpaceEditor> Editor = RaiseEditor();
		return Editor.IsValid() && Narrative && Editor->GoToAsset(Narrative);
	}

	int32 ShowAll(TConstArrayView<UObject*> Assets)
	{
		TArray<UNarrativeDataAsset*> Narrative;
		for (UObject* Asset : Assets)
		{
			if (UNarrativeDataAsset* Each = Cast<UNarrativeDataAsset>(Asset))
			{
				Narrative.Add(Each);
			}
		}
		const TSharedPtr<SNarrativeSpaceEditor> Editor = RaiseEditor();
		return Editor.IsValid() ? Editor->ShowAssets(Narrative) : 0;
	}

	FSlateIcon GetIcon()
	{
		return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Find");
	}

	FText GetLabel()
	{
		return LOCTEXT("ShowInNarrativeSpace", "Show in Narrative Space");
	}

	FText GetTooltip()
	{
		return LOCTEXT("ShowInNarrativeSpaceTip", "Open the Narrative Space editor on this asset: its two most relevant axes, selected and centred.");
	}

	void AddMenuEntry(FToolMenuSection& Section, TConstArrayView<FAssetData> Assets)
	{
		// By class alone, so building the menu loads nothing.
		const FAssetData* Narrative = Assets.FindByPredicate([](const FAssetData& Each)
		{
			const UClass* Class = Each.GetClass();
			return Class && Class->IsChildOf<UNarrativeDataAsset>();
		});
		if (!Narrative)
		{
			return;
		}
		const FSoftObjectPath Path = Narrative->GetSoftObjectPath();
		Section.AddMenuEntry("ShowInNarrativeSpace", GetLabel(), GetTooltip(), GetIcon(),
			FUIAction(FExecuteAction::CreateLambda([Path] { Show(Path.TryLoad()); })));
	}
}

#undef LOCTEXT_NAMESPACE
