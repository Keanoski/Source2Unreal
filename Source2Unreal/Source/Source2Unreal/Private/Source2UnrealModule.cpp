// Copyright (c) 2026 .keano. MIT License.
// Adds "Import CS2 Map (.vmap, .vpk)..." to the File and Tools menus.
#include "Framework/Application/SlateApplication.h"
#include "IDetailsView.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "VmapImportLibrary.h"
#include "VmapImportOptions.h"
#include "VmapLog.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

DEFINE_LOG_CATEGORY(LogVmapImporter);

#define LOCTEXT_NAMESPACE "Source2Unreal"

class FSource2UnrealModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FSource2UnrealModule::RegisterMenus));
	}

	virtual void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
	}

private:
	void RegisterMenus()
	{
		const FToolMenuOwnerScoped OwnerScoped(this);
		for (const TCHAR* MenuName : { TEXT("LevelEditor.MainMenu.File"), TEXT("LevelEditor.MainMenu.Tools") })
		{
			UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(MenuName);
			FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("CS2"), LOCTEXT("Section", "Counter-Strike 2"));
			Section.AddMenuEntry(TEXT("ImportCS2Vmap"), LOCTEXT("Import", "Import CS2 Map (.vmap, .vpk)..."),
				LOCTEXT("ImportTip", "Turn a Counter-Strike 2 map into a level."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Import")),
				FUIAction(FExecuteAction::CreateStatic(&FSource2UnrealModule::ShowDialog)));
		}
	}

	static void ShowDialog()
	{
		UVmapImportOptions* Options = GetMutableDefault<UVmapImportOptions>();
		Options->LoadOldSettings();

		FDetailsViewArgs Arguments;
		Arguments.bAllowSearch = false;
		Arguments.bHideSelectionTip = true;
		Arguments.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		const TSharedRef<IDetailsView> Details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(Arguments);
		Details->SetObject(Options);

		bool bImport = false;
		const TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(LOCTEXT("Title", "Source2Unreal.keano - Import CS2 Map"))
			.ClientSize(FVector2D(620, 760))
			.SupportsMinimize(false)
			.SupportsMaximize(false);
		const TWeakPtr<SWindow> WeakWindow = Window;
		const auto Close = [WeakWindow, &bImport](bool bAccept)
		{
			bImport = bAccept;
			if (const TSharedPtr<SWindow> Pinned = WeakWindow.Pin()) { Pinned->RequestDestroyWindow(); }
			return FReply::Handled();
		};
		Window->SetContent(
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
			.Padding(8.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					Details
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 8.0f, 0.0f, 0.0f)
				[
					SNew(SUniformGridPanel).SlotPadding(FMargin(4.0f))
					+ SUniformGridPanel::Slot(0, 0)
					[
						SNew(SButton).HAlign(HAlign_Center)
						.ButtonStyle(FAppStyle::Get(), TEXT("PrimaryButton"))
						.Text(LOCTEXT("ImportButton", "Import"))
						.IsEnabled_Lambda([Options]() { return FPaths::FileExists(Options->MapFile.FilePath); })
						.OnClicked_Lambda([Close]() { return Close(true); })
					]
					+ SUniformGridPanel::Slot(1, 0)
					[
						SNew(SButton).HAlign(HAlign_Center)
						.Text(LOCTEXT("CancelButton", "Cancel"))
						.OnClicked_Lambda([Close]() { return Close(false); })
					]
				]
			]);
		FSlateApplication::Get().AddModalWindow(Window, FSlateApplication::Get().GetActiveTopLevelWindow());

		Options->SaveConfig();
		if (!bImport) { return; }

		const FVmapImportResult Result = UVmapImportLibrary::ImportVmapWithOptions(Options);
		if (!Result.bSuccess)
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Result.Error), LOCTEXT("Failed", "Source2Unreal.keano"));
			return;
		}
		FString Text = FString::Printf(TEXT("%s\n\n%d mesh actors\n%d props (%d smart props rebuilt, %d animated)\n%d lights\n%d spawns and other entities"),
			*Result.LevelPath, Result.NumMeshActors, Result.NumProps, Result.NumSmartProps, Result.NumAnimated, Result.NumLights, Result.NumEntities);
		constexpr int32 MaxShown = 15;
		for (int32 Index = 0; Index < FMath::Min(MaxShown, Result.Warnings.Num()); ++Index) { Text += (Index == 0 ? TEXT("\n\n") : TEXT("\n")) + Result.Warnings[Index]; }
		if (Result.Warnings.Num() > MaxShown) { Text += FString::Printf(TEXT("\n... and %d more, see the Output Log."), Result.Warnings.Num() - MaxShown); }
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text), LOCTEXT("Done", "Source2Unreal.keano - map imported"));
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FSource2UnrealModule, Source2Unreal)
