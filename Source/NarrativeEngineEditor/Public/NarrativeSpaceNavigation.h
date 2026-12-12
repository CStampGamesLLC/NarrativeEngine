#pragma once

#include "CoreMinimal.h"
#include "Textures/SlateIcon.h"

struct FAssetData;
struct FToolMenuSection;

/**
 * Taking the user to an asset's point in the Narrative Space editor, for any tool: a details button, a graph node, a
 * context menu. Opens (or raises) the Narrative Space tab, tags the asset's two most relevant axes, widens whatever
 * filter would hide it, then selects and centres it (SNarrativeSpaceEditor::GoToAsset).
 */
namespace NarrativeSpaceNavigation
{
	/** Whether Asset has a point to go to: a narrative data asset with a position in the space. */
	NARRATIVEENGINEEDITOR_API bool CanShow(const UObject* Asset);

	/** Goes to Asset's point. False, changing nothing but raising the tab, when it has none. */
	NARRATIVEENGINEEDITOR_API bool Show(UObject* Asset);

	/** Selects and frames whichever of Assets the space's current axes plot. Returns how many. */
	NARRATIVEENGINEEDITOR_API int32 ShowAll(TConstArrayView<UObject*> Assets);

	/** The command's icon and wording, so every tool offers it alike. */
	NARRATIVEENGINEEDITOR_API FSlateIcon GetIcon();
	NARRATIVEENGINEEDITOR_API FText GetLabel();
	NARRATIVEENGINEEDITOR_API FText GetTooltip();

	/** Adds "Show in Narrative Space" to Section for the first of Assets that is a narrative data asset (none: nothing). */
	NARRATIVEENGINEEDITOR_API void AddMenuEntry(FToolMenuSection& Section, TConstArrayView<FAssetData> Assets);
}
