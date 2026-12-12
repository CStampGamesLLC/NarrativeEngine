#include "NarrativeEngineEditor.h"

#include "HAL/IConsoleManager.h"
#include "NarrativeDialogDetails.h"
#include "NarrativeVectorMigrationLibrary.h"
#include "PropertyEditorModule.h"
#include "VectorNDCustomization.h"
#include "Framework/Docking/TabManager.h"
#include "SNarrativeSpaceEditor.h"
#include "ContentBrowserMenuContexts.h"
#include "NarrativeSpaceNavigation.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "FNarrativeEngineEditorModule"

void FNarrativeEngineEditorModule::StartupModule()
{
	if (!IsRunningCommandlet())
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner("NarrativeSpace", FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SNarrativeSpaceEditor)];
		}))
		.SetDisplayName(LOCTEXT("NarrativeSpace", "Narrative Space"))
		.SetTooltipText(LOCTEXT("NarrativeSpaceTip", "Visually author FVectorND data asset coordinates."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory());
		MenuStartupHandle = UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([this]
		{
			FToolMenuOwnerScoped Owner(this);
			UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools");
			Menu->FindOrAddSection("NarrativeEngine").AddMenuEntry("NarrativeSpace",
				LOCTEXT("OpenNarrativeSpace", "Narrative Space"), LOCTEXT("OpenNarrativeSpaceTip", "Open the narrative space asset editor."),
				FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(FName("NarrativeSpace")); })));
			// Right-click a narrative data asset: go to its point in the space.
			if (UToolMenu* AssetMenu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu"))
			{
				AssetMenu->FindOrAddSection("CommonAssetActions").AddDynamicEntry("ShowInNarrativeSpace",
					FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
					{
						if (const UContentBrowserAssetContextMenuContext* Context = Section.FindContext<UContentBrowserAssetContextMenuContext>())
						{
							NarrativeSpaceNavigation::AddMenuEntry(Section, Context->SelectedAssets);
						}
					}));
			}
		}));
	}
	FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").RegisterCustomPropertyTypeLayout(
		"VectorND", FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVectorNDCustomization::MakeInstance));
	FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").RegisterCustomClassLayout(
		"NarrativeDialogDef", FOnGetDetailCustomizationInstance::CreateStatic(&FNarrativeDialogDetails::MakeInstance));
	PreviewMigrationCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("Narrative.VectorND.PreviewMigration"), TEXT("Validate legacy narrative vectors. Optional content path (default /Game). No saves."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UNarrativeVectorMigrationLibrary::PreviewVectorMigration(Args.IsEmpty() ? TEXT("/Game") : Args[0]);
		}), ECVF_Default);
	MigrateCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("Narrative.VectorND.Migrate"), TEXT("Validate and offer to save converted narrative assets. Optional content path (default /Game)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UNarrativeVectorMigrationLibrary::MigrateVectorAssets(Args.IsEmpty() ? TEXT("/Game") : Args[0]);
		}), ECVF_Default);
}

void FNarrativeEngineEditorModule::ShutdownModule()
{
	if (!IsRunningCommandlet())
	{
		UToolMenus::UnRegisterStartupCallback(MenuStartupHandle);
		UToolMenus::UnregisterOwner(this);
		if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FName("NarrativeSpace"))) { Tab->RequestCloseTab(); }
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner("NarrativeSpace");
	}
	IConsoleManager::Get().UnregisterConsoleObject(PreviewMigrationCommand);
	IConsoleManager::Get().UnregisterConsoleObject(MigrateCommand);
	if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyEditor->UnregisterCustomPropertyTypeLayout("VectorND");
		PropertyEditor->UnregisterCustomClassLayout("NarrativeDialogDef");
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FNarrativeEngineEditorModule, NarrativeEngineEditor)
