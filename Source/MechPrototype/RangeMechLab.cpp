#include "RangeMechLab.h"
#include "RangeKeyBindings.h"
#include "RangeClassicAudio.h"
#include "RangeMechLabDrag.h"
#include "RangeLargePulseStudy.h"
#include "RangeNativeTimberWolf.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfMounts.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

using MechChassis::ERegion;

namespace
{
bool ExceedsChassisTonnage(const Armory::FLoadout& Fit)
{
    return !Fit.FitsChassisTonnage();
}

namespace MechLabUI
{
const FLinearColor Panel(FColor(17, 19, 22));
const FLinearColor Header(FColor(47, 50, 55));
const FLinearColor Control(FColor(57, 62, 67));
const FLinearColor Edge(FColor(82, 88, 95));
const FLinearColor Selected(FColor(25, 100, 125));
const FLinearColor Bright(FColor(239, 241, 241));
const FLinearColor Muted(FColor(180, 187, 191));
const FLinearColor Cyan(FColor(64, 211, 250));
const FLinearColor Gold(FColor(255, 193, 51));

const TCHAR* RegionId(ERegion Region)
{
    static constexpr const TCHAR* Ids[] = {TEXT("Hull"), TEXT("Cockpit"), TEXT("LeftArm"), TEXT("RightArm"),
        TEXT("LeftLeg"), TEXT("RightLeg"), TEXT("LeftTorso"), TEXT("RightTorso")};
    static_assert(UE_ARRAY_COUNT(Ids) == MechChassis::RegionCount);
    return Ids[MechChassis::ToIndex(Region)];
}

const TCHAR* EngineName(Armory::EEngineType Type)
{
    switch (Type)
    {
    case Armory::EEngineType::ClanXL: return TEXT("Clan XL");
    case Armory::EEngineType::Standard: return TEXT("Standard");
    case Armory::EEngineType::XLR: return TEXT("XLR");
    }
    return TEXT("");
}

const TCHAR* AmmoId(Armory::EAmmo Ammo)
{
    switch (Ammo)
    {
    case Armory::EAmmo::MachineGun: return TEXT("MG");
    case Armory::EAmmo::MachineGunHalf: return TEXT("MG (half-ton)");
    case Armory::EAmmo::LRM: return TEXT("LRM");
    case Armory::EAmmo::AMS: return TEXT("AMS");
    case Armory::EAmmo::Gauss: return TEXT("Gauss");
    case Armory::EAmmo::ClanGauss: return TEXT("Clan Gauss");
    case Armory::EAmmo::AC5: return TEXT("AC/5");
    case Armory::EAmmo::AC10: return TEXT("AC/10");
    case Armory::EAmmo::LB10X: return TEXT("LB 10-X");
    case Armory::EAmmo::StreakSRM: return TEXT("IS Streak SRM");
    case Armory::EAmmo::ClanStreakSRM: return TEXT("Clan Streak SRM");
    case Armory::EAmmo::AC2: return TEXT("AC/2");
    case Armory::EAmmo::UltraAC2: return TEXT("UAC/2");
    case Armory::EAmmo::UltraAC10: return TEXT("UAC/10");
    case Armory::EAmmo::UltraAC20: return TEXT("UAC/20");
    case Armory::EAmmo::ClanUltraAC2: return TEXT("C-UAC/2");
    case Armory::EAmmo::ClanUltraAC5: return TEXT("C-UAC/5");
    case Armory::EAmmo::ClanUltraAC10: return TEXT("C-UAC/10");
    case Armory::EAmmo::ClanUltraAC20: return TEXT("C-UAC/20");
    case Armory::EAmmo::ClanUltraAC5Half: return TEXT("C-UAC/5 (half-ton)");
    case Armory::EAmmo::ClanUltraAC10Half: return TEXT("C-UAC/10 (half-ton)");
    case Armory::EAmmo::NARC: return TEXT("NARC");
    case Armory::EAmmo::NARCHalf: return TEXT("NARC (half-ton)");
    case Armory::EAmmo::SRMArtemis: return TEXT("SRM + ART");
    case Armory::EAmmo::SRMArtemisHalf: return TEXT("SRM + ART (half-ton)");
    case Armory::EAmmo::LRMArtemis: return TEXT("LRM + ART");
    case Armory::EAmmo::LRMArtemisHalf: return TEXT("LRM + ART (half-ton)");
    case Armory::EAmmo::LB2X: return TEXT("LB 2-X");
    case Armory::EAmmo::LB2XHalf: return TEXT("LB 2-X (half-ton)");
    case Armory::EAmmo::RotaryAC2: return TEXT("RAC/2");
    case Armory::EAmmo::RotaryAC2Half: return TEXT("RAC/2 (half-ton)");
    case Armory::EAmmo::RotaryAC5: return TEXT("RAC/5");
    case Armory::EAmmo::RotaryAC5Half: return TEXT("RAC/5 (half-ton)");
    case Armory::EAmmo::HeavyMachineGun: return TEXT("HEAVY MG");
    case Armory::EAmmo::HeavyMachineGunHalf: return TEXT("HEAVY MG (half-ton)");
    case Armory::EAmmo::MRM: return TEXT("MRM40");
    case Armory::EAmmo::MRMHalf: return TEXT("MRM40 (half-ton)");
    case Armory::EAmmo::ClanLB2X: return TEXT("C-LB 2-X");
    case Armory::EAmmo::ClanLB2XHalf: return TEXT("C-LB 2-X (half-ton)");
    case Armory::EAmmo::ClanLB5X: return TEXT("C-LB 5-X");
    case Armory::EAmmo::ClanLB5XHalf: return TEXT("C-LB 5-X (half-ton)");
    case Armory::EAmmo::ClanLB10X: return TEXT("C-LB 10-X");
    case Armory::EAmmo::ClanLB10XHalf: return TEXT("C-LB 10-X (half-ton)");
    case Armory::EAmmo::ClanLB20X: return TEXT("C-LB 20-X");
    case Armory::EAmmo::ClanLB20XHalf: return TEXT("C-LB 20-X (half-ton)");
    case Armory::EAmmo::ClanLRMArtemis: return TEXT("C-LRM + ART");
    case Armory::EAmmo::ClanLRMArtemisHalf: return TEXT("C-LRM + ART (half-ton)");
    case Armory::EAmmo::ClanSRMArtemis: return TEXT("C-SRM + ART");
    case Armory::EAmmo::ClanSRMArtemisHalf: return TEXT("C-SRM + ART (half-ton)");
    case Armory::EAmmo::ClanNARC: return TEXT("C-NARC");
    case Armory::EAmmo::ClanNARCHalf: return TEXT("C-NARC (half-ton)");
    case Armory::EAmmo::ClanLightMachineGun: return TEXT("C-LIGHT MG");
    case Armory::EAmmo::ClanLightMachineGunHalf: return TEXT("C-LIGHT MG (half-ton)");
    case Armory::EAmmo::ClanHeavyMachineGun: return TEXT("C-HEAVY MG");
    case Armory::EAmmo::ClanHeavyMachineGunHalf: return TEXT("C-HEAVY MG (half-ton)");
    case Armory::EAmmo::ClanATM: return TEXT("C-ATM");
    case Armory::EAmmo::ClanATMHalf: return TEXT("C-ATM (half-ton)");
    case Armory::EAmmo::UltraAC5: return TEXT("UAC/5");
    case Armory::EAmmo::AC20: return TEXT("AC/20");
    case Armory::EAmmo::SRM: return TEXT("SRM");
    default: return TEXT("");
    }
}

const TCHAR* RegionName(ERegion Region)
{
    switch (Region)
    {
    case ERegion::Hull: return TEXT("Center torso");
    case ERegion::Cockpit: return TEXT("Head");
    case ERegion::LeftArm: return TEXT("Left arm");
    case ERegion::RightArm: return TEXT("Right arm");
    case ERegion::LeftTorso: return TEXT("Left torso");
    case ERegion::RightTorso: return TEXT("Right torso");
    case ERegion::LeftLeg: return TEXT("Left leg");
    case ERegion::RightLeg: return TEXT("Right leg");
    }
    return TEXT("");
}

const TCHAR* FamilyName(Armory::ESocketKind Kind)
{
    switch (Kind)
    {
    case Armory::ESocketKind::Energy: return TEXT("Energy");
    case Armory::ESocketKind::Ballistic: return TEXT("Ballistic");
    case Armory::ESocketKind::Missile: return TEXT("Missile");
    case Armory::ESocketKind::AMS: return TEXT("AMS");
    default: return TEXT("No hardpoint");
    }
}

FLinearColor FamilyColor(Armory::ESocketKind Kind)
{
    switch (Kind)
    {
    case Armory::ESocketKind::Energy: return FLinearColor(FColor(232, 203, 54));
    case Armory::ESocketKind::Ballistic: return FLinearColor(FColor(190, 125, 255));
    case Armory::ESocketKind::Missile: return FLinearColor(FColor(255, 141, 102));
    case Armory::ESocketKind::AMS: return FLinearColor(FColor(167, 213, 71));
    default: return Muted;
    }
}

const char* EquippedId(const Armory::FLoadout& Fit, ERegion Section, int32 Local)
{
    return Fit.ItemIdAt(Fit.MountIndex(Section, Local));
}

FString ItemTitle(const char* Id)
{
    if (!Id || !*Id) return TEXT("Empty hardpoint");
    if (Armory::SameId(Id, "AMS")) return TEXT("Automatic AMS");
    if (Armory::SameId(Id, Armory::ERLargeLaser.Id)) return TEXT("ER large laser");
    if (Armory::SameId(Id, Armory::ERMediumLaser.Id)) return TEXT("ER medium laser");
    if (Armory::SameId(Id, Armory::MediumPulseLaser.Id)) return TEXT("Medium pulse laser");
    if (Armory::SameId(Id, Armory::MachineGun.Id)) return TEXT("Machine gun");
    if (Armory::SameId(Id, Armory::GaussRifle.Id)) return TEXT("Clan Gauss rifle");
    if (const auto* Definition = Armory::Find(Id)) return UTF8_TO_TCHAR(Definition->Name);
    return UTF8_TO_TCHAR(Id);
}

FString LayoutDescription(const Armory::FPodLayout& Pod)
{
    TArray<FString> Terms;
    for (auto Kind : {Armory::ESocketKind::Energy, Armory::ESocketKind::Ballistic, Armory::ESocketKind::Missile, Armory::ESocketKind::AMS})
    {
        int32 Count = 0;
        for (int32 I = 0; Pod.Sockets[I]; ++I)
            if (Pod.Kind(I) == Kind) ++Count;
        if (Count) Terms.Add(FString::Printf(TEXT("%d %s"), Count, FamilyName(Kind)));
    }
    return Terms.IsEmpty() ? FString(TEXT("No weapon hardpoints")) : FString::Join(Terms, TEXT("  /  "));
}

const FSlateBrush* Brush() { return FCoreStyle::Get().GetBrush("WhiteBrush"); }

TSharedRef<STextBlock> Label(const FString& Value, int32 Size, FLinearColor Color, bool bBold = false, bool bWrap = false)
{
    return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(Color).AutoWrapText(bWrap)
        .Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size));
}

TSharedRef<SBorder> Fill(FLinearColor Color, FMargin Padding, const TSharedRef<SWidget>& Content)
{
    return SNew(SBorder).BorderImage(Brush()).BorderBackgroundColor(Color).Padding(Padding)[Content];
}

const FButtonStyle& ButtonStyle()
{
    static const FButtonStyle Style = FButtonStyle()
        .SetNormal(FSlateRoundedBoxBrush(FLinearColor(.78f, .78f, .78f), 0.f))
        .SetHovered(FSlateRoundedBoxBrush(FLinearColor::White, 0.f))
        .SetPressed(FSlateRoundedBoxBrush(FLinearColor(.58f, .58f, .58f), 0.f))
        .SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
    return Style;
}

TSharedRef<SButton> Button(const FOnClicked& Click, TAttribute<FSlateColor> Color,
    const TSharedRef<SWidget>& Content, FMargin Padding = FMargin(7, 4), FOnDragDetected Drag = {})
{
    return SNew(SButton).ButtonStyle(&ButtonStyle()).ButtonColorAndOpacity(Color)
        .ContentPadding(Padding).HAlign(HAlign_Fill).VAlign(VAlign_Center)
        .Cursor(EMouseCursor::Hand).OnClicked(Click).AllowDragDrop(Drag.IsBound()).OnSlateButtonDragDetected(Drag)[Content];
}

TSharedRef<SWidget> ValueLine(const FString& Name, const FString& Value, bool bProminent = false)
{
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[Label(Name, 9, Muted)]
        + SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0).VAlign(VAlign_Center)[Label(Value, bProminent ? 14 : 10, Gold, true)];
}

FReply FocusPage(SRangeMechLab& Page)
{
    return FReply::Handled().SetUserFocus(Page.AsShared(), EFocusCause::SetDirectly);
}
}
}

void SRangeMechLab::Construct(const FArguments& InArgs)
{
    Draft = InitialFit = InArgs._Loadout;
    StarterFit = Draft.UsesStockPorts() ? Armory::FactoryFit(Draft) : Armory::MechLabStarterFit(Draft.Chassis());
    Draft.KeepSinkLocations();
    InitialFit = Draft;
    StarterFit.KeepSinkLocations();
    Space = Draft.CriticalFit();
    WorldContext = InArgs._WorldContext;
    bWasOverweight = ExceedsChassisTonnage(Draft);
    Apply = InArgs._OnApply;
    DraftChanged = InArgs._OnDraftChanged;
    Cancel = InArgs._OnCancel;
    EnsureActiveSocket();

    ChildSlot.HAlign(HAlign_Left)
    [
        SNew(SBox).WidthOverride_Lambda([this]
        {
            const double Available = GetCachedGeometry().GetLocalSize().X;
            return FOptionalSize(Available > 0. ? (bShowPreview ? FMath::Min(Available, FMath::Max(710., Available * .62)) : Available) : 1000.);
        })
        [SNew(SVerticalBox)
        + SVerticalBox::Slot().FillHeight(1.f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(.73f).Padding(0, 0, 8, 0)
            [SNew(SScrollBox).ScrollBarThickness(FVector2f(5, 5))
                .ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[MakeDiagram()]]
            + SHorizontalBox::Slot().FillWidth(.27f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().FillHeight(1.f)[SAssignNew(Warehouse, SBox)]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[MakeFitStats()]
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[MakeFooter()]]
    ];
    RefreshWarehouse();
}

TSharedRef<SWidget> SRangeMechLab::MakeDiagram()
{
    const auto Diagram = SNew(SHorizontalBox);
    const auto AddColumn = [this, &Diagram](ERegion Upper, float Offset, TOptional<ERegion> Lower = {})
    {
        const auto Column = SNew(SVerticalBox);
        const auto AddRegion = [this, &Column](ERegion Region, float Gap)
        {
            auto& Card = Cards[MechChassis::ToIndex(Region)];
            Column->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[SAssignNew(Card, SBox)[MakeSectionCard(Region)]];
        };
        AddRegion(Upper, Offset);
        if (Lower.IsSet()) AddRegion(Lower.GetValue(), 5.f);
        Diagram->AddSlot().FillWidth(1.f).Padding(0, 0, 3, 0).VAlign(VAlign_Top)[Column];
    };
    AddColumn(ERegion::RightArm, 28.f);
    AddColumn(ERegion::RightTorso, 12.f, ERegion::RightLeg);
    AddColumn(ERegion::Cockpit, 0.f, ERegion::Hull);
    AddColumn(ERegion::LeftTorso, 12.f, ERegion::LeftLeg);
    AddColumn(ERegion::LeftArm, 28.f);
    return Diagram;
}

FString SRangeMechLab::StationName(ERegion Region, int32 Local) const
{
    if (!Draft.SameChassis(Armory::TimberWolfStock)) return FString::Printf(TEXT("%s %d"), MechLabUI::FamilyName(Draft.MountKind(Draft.MountIndex(Region, Local))), Local + 1);
    const auto Port = TimberWolf::MountPort(Draft, Region, Local);
    return UTF8_TO_TCHAR(TimberWolf::PortLabel(Port));
}

TSharedRef<SWidget> SRangeMechLab::MakeArmorControl(ERegion Region, bool bRear)
{
    const bool Torso = MechChassis::HasSeparateRearArmor(Region);
    const auto Limit = [this, Region, bRear] { return Draft.ArmorCap(Region) - Draft.Armor(Region, !bRear); };
    const auto Slider = SNew(SSlider).MouseUsesStep(true).IsEnabled_Lambda([Limit] { return Limit() > 0; })
        .StepSize_Lambda([Limit] { return 1.f / FMath::Max(1, Limit()); })
        .Value_Lambda([this, Region, bRear, Limit] { return static_cast<float>(Draft.Armor(Region, bRear)) / FMath::Max(1, Limit()); })
        .OnValueChanged_Lambda([this, Region, bRear, Limit](float Value) { SetArmorFacing(Region, bRear, FMath::RoundToInt(Value * Limit())); });
    Slider->SetTag(FName(*FString::Printf(TEXT("Lab.Armor.%s.%s"), MechLabUI::RegionId(Region), bRear ? TEXT("Rear") : TEXT("Front"))));
    Slider->SetToolTipText(FText::FromString(FString::Printf(TEXT("%d armor points available for %s%s."), Draft.ArmorCap(Region),
        MechLabUI::RegionName(Region), Torso ? TEXT(" across both facings") : TEXT(""))));
    const auto Step = [this, Region, bRear](int Delta, const TCHAR* Caption)
    {
        return MechLabUI::Button(FOnClicked::CreateLambda([this, Region, bRear, Delta]
        {
            SetArmorFacing(Region, bRear, Draft.Armor(Region, bRear) + Delta);
            return FReply::Handled();
        }), MechLabUI::Control, MechLabUI::Label(Caption, 10, MechLabUI::Bright), FMargin(4, 0));
    };
    return MechLabUI::Fill(MechLabUI::Panel, FMargin(6, 1), SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
            [MechLabUI::Label(bRear ? TEXT("Rear armor") : Torso ? TEXT("Front armor") : TEXT("Armor"), 9, MechLabUI::Muted)]
            + SHorizontalBox::Slot().AutoWidth()
            [Step(-1, TEXT("−"))]
            + SHorizontalBox::Slot().AutoWidth().Padding(3, 0)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)).ColorAndOpacity(MechLabUI::Gold)
                .Text_Lambda([this, Region, bRear] { return FText::AsNumber(Draft.Armor(Region, bRear)); })]
            + SHorizontalBox::Slot().AutoWidth()[Step(1, TEXT("+"))]]
        + SVerticalBox::Slot().AutoHeight()[Slider]);
}

TSharedRef<SWidget> SRangeMechLab::MakeSectionCard(ERegion Region)
{
    using namespace RangeLabDrag;
    const auto& RegionDef = MechChassis::GetRegionDefinition(*Draft.Chassis().Armor, Region);
    const auto Body = SNew(SVerticalBox);
    const auto Select = FOnClicked::CreateLambda([this, Region]()
    {
        SelectSection(Region);
        return FReply::Handled();
    });
    const auto HeaderButton = MechLabUI::Button(Select, TAttribute<FSlateColor>::CreateLambda([this, Region]()
            { return FSlateColor(Section == Region ? MechLabUI::Selected : MechLabUI::Header); }),
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.f)
            [SNew(STextBlock).Text(FText::FromString(FString(MechLabUI::RegionName(Region)).ToUpper())).AutoWrapText(true)
                .ColorAndOpacity(MechLabUI::Bright)
                .Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 11))]
            + SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0).VAlign(VAlign_Center)
            [SNew(SBox).WidthOverride(4).HeightOverride(4).ToolTipText(FText::FromString(TEXT("Edited section")))
                .Visibility_Lambda([this, Region]() { return IsSectionModified(Region) ? EVisibility::Visible : EVisibility::Collapsed; })
                [MechLabUI::Fill(MechLabUI::Gold, 0, SNullWidget::NullWidget)]], FMargin(6, 5));
    HeaderButton->SetTag(FName(*FString::Printf(TEXT("Lab.Region.%s"), MechLabUI::RegionId(Region))));
    Body->AddSlot().AutoHeight()[HeaderButton];
    Body->AddSlot().AutoHeight()[MakeArmorControl(Region, false)];
    if (MechChassis::HasSeparateRearArmor(Region)) Body->AddSlot().AutoHeight()[MakeArmorControl(Region, true)];
    Body->AddSlot().AutoHeight().Padding(0, 1)[MechLabUI::Fill(MechLabUI::Header, FMargin(7, 2), MechLabUI::ValueLine(TEXT("Structure"), FString::FromInt(FMath::RoundToInt(RegionDef.MaxStructure))))];

    const auto Index = MechChassis::ToIndex(Region);
    const int Free = Space.FreeBySection[Index];
    const int Capacity = Armory::SectionCapacity[Index];
    const auto Slots = SNew(SHorizontalBox);
    for (int I = 0; I < Capacity; ++I)
        Slots->AddSlot().FillWidth(1.f).Padding(1, 0)[SNew(SBox).HeightOverride(4.f)
            [MechLabUI::Fill(I < Capacity - Free ? MechLabUI::Edge : MechLabUI::Cyan, 0, SNullWidget::NullWidget)]];
    const FString SlotText = Free < 0 ? FString::Printf(TEXT("%d slots over capacity"), -Free) :
        FString::Printf(TEXT("%d / %d slots free"), Free, Capacity);
    Body->AddSlot().AutoHeight().Padding(6, 3)[MechLabUI::Label(SlotText, 10, Free < 0 ? MechLabUI::Gold : MechLabUI::Cyan, true)];
    Body->AddSlot().AutoHeight().Padding(5, 0, 5, 4)[Slots];
    const auto Fittings = SNew(SVerticalBox);
    for (int32 Local = 0; Local < Draft.MountCount(Region); ++Local)
    {
        const int32 Mount = Draft.MountIndex(Region, Local);
        if (!Draft.IsActive(Mount)) continue;
        const auto Kind = Draft.MountKind(Mount);
        const FString Station = StationName(Region, Local);
        const auto ItemButton = MechLabUI::Button(FOnClicked::CreateLambda([this, Region, Local]()
        {
            if (PlacementItem && !CompatibleMounts.Contains(Draft.MountIndex(Region, Local)))
                return FReply::Handled();
            Section = Region;
            Socket = Local;
            bExplicitMount = true;
            bReviewingMount = PlacementItem.IsSet();
            Tab = EWarehouseTab::Equipment;
            RefreshWarehouse();
            return FReply::Handled();
        }), TAttribute<FSlateColor>::CreateLambda([this, Region, Local, Kind]()
        {
            if (PlacementItem)
            {
                if (bReviewingMount && Region == Section && Local == Socket) return FSlateColor(MechLabUI::Selected);
                return FSlateColor(CompatibleMounts.Contains(Draft.MountIndex(Region, Local)) ?
                    FLinearColor(FColor(34, 84, 77)) : MechLabUI::Panel);
            }
            if (Region == Section && Local == Socket) return FSlateColor(MechLabUI::Selected);
            return FSlateColor(MechLabUI::FamilyColor(Kind) * .23f + MechLabUI::Panel * .77f);
        }),
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Fill)
        [SNew(SBox).WidthOverride(4.f)[MechLabUI::Fill(MechLabUI::FamilyColor(Kind), 0, SNullWidget::NullWidget)]]
        + SHorizontalBox::Slot().FillWidth(1.f).Padding(5, 0, 0, 0)
        [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).ColorAndOpacity(MechLabUI::Bright).AutoWrapText(true)
            .Text_Lambda([this, Mount]()
            {
                const char* Id = Draft.ItemIdAt(Mount);
                const auto* Weapon = Draft.WeaponAt(Mount);
                const FString Name = *Id ? FString::Printf(TEXT("%s  ·  %d"), *MechLabUI::ItemTitle(Id), Weapon ? int(Weapon->Slots) : 1) :
                    FString::Printf(TEXT("Open %s mount"), MechLabUI::FamilyName(Draft.MountKind(Mount)));
                return FText::FromString(CompatibleMounts.Contains(Mount) ? TEXT("↳ ") + Name : Name);
            })], FMargin(3, 4),
            FOnDragDetected::CreateLambda([this, Region, Local](const FGeometry&, const FPointerEvent& Pointer)
            {
                const char* Id = MechLabUI::EquippedId(Draft, Region, Local);
                return *Id ? Begin(AsShared(), FItem::Weapon(Id, Region, Local), MechLabUI::ItemTitle(Id), Pointer) : FReply::Unhandled();
            }));
        ItemButton->SetTag(FName(*FString::Printf(TEXT("Lab.Socket.%s.%d"), MechLabUI::RegionId(Region), Local)));
        ItemButton->SetEnabled(TAttribute<bool>::CreateLambda([this, Mount]
            { return !PlacementItem || CompatibleMounts.Contains(Mount); }));
        FString Tooltip = FString::Printf(TEXT("%s / %s hardpoint"), *Station, MechLabUI::FamilyName(Kind));
        if (Draft.SameChassis(Armory::TimberWolfStock))
        {
            const auto Exit = TimberWolf::PortExit(TimberWolf::MountPort(Draft, Region, Local), Region == ERegion::LeftArm || Region == ERegion::LeftTorso);
            const auto* Pulse = RangeLargePulseStudy::Station(Draft, Draft.MountIndex(Region, Local));
            const double Height = ((Pulse ? Pulse->Tip.Z : Exit.Z) - TimberWolf::SightRest.Z) / 100.;
            Tooltip += FString::Printf(TEXT("\nResting muzzle %.2f m %s cockpit sight"), FMath::Abs(Height), Height >= 0.f ? TEXT("above") : TEXT("below"));
        }
        if (*MechLabUI::EquippedId(Draft, Region, Local))
            Tooltip += TEXT("\nDrop outside the mech layout to remove.");
        ItemButton->SetToolTipText(FText::FromString(Tooltip));
        Fittings->AddSlot().AutoHeight().Padding(0, 0, 0, 2)[WithDropTarget({ETarget::Socket, Region, Local}, ItemButton)];
    }

    if (Draft.ActiveCount(Region) || Draft.HasPods(Region))
    {
        Body->AddSlot().AutoHeight().Padding(6, 5, 4, 3)[MechLabUI::Label(TEXT("HARDPOINTS"), 9, MechLabUI::Muted, true)];
        if (!Draft.ActiveCount(Region))
            Fittings->AddSlot().AutoHeight().Padding(3, 2)[MechLabUI::Label(TEXT("No hardpoints"), 10, MechLabUI::Muted)];
        Body->AddSlot().AutoHeight().Padding(3, 0)[Fittings];
    }
    if (Draft.HasPods(Region))
    {
        const auto PodButton = MechLabUI::Button(FOnClicked::CreateLambda([this, Region]()
        {
            ResetWeaponPlacement();
            bExplicitMount = false;
            Section = Region;
            EnsureActiveSocket();
            Tab = EWarehouseTab::Pods;
            RefreshWarehouse();
            return FReply::Handled();
        }), MechLabUI::Control,
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.f)[MechLabUI::Label(TEXT("OmniPod"), 9, MechLabUI::Bright)]
            + SHorizontalBox::Slot().AutoWidth()[MechLabUI::Label(UTF8_TO_TCHAR(Armory::PresetId(Draft.GetPreset(Region))), 9, MechLabUI::Cyan, true)],
            FMargin(5, 3));
        PodButton->SetToolTipText(FText::FromString(TEXT("Choose an OmniPod layout for this section")));
        PodButton->SetTag(FName(*FString::Printf(TEXT("Lab.Pod.%s"), MechLabUI::RegionId(Region))));
        Body->AddSlot().AutoHeight().Padding(3, 3)[PodButton];
    }
    else if (const int PodId = Draft.FactoryOmniPodId(Region))
    {
        const auto* Set = Draft.FactoryOmniPodSet(Region);
        const FString ItemId = FString::Printf(TEXT("#%d"), PodId);
        const auto Row = MechLabUI::Fill(MechLabUI::Header, FMargin(5, 3),
            MechLabUI::ValueLine(TEXT("Factory OmniPod"), Set ? FString(UTF8_TO_TCHAR(Set)) : ItemId));
        Row->SetToolTipText(FText::FromString(ItemId));
        Body->AddSlot().AutoHeight().Padding(3, 3)[Row];
    }
    for (const auto Ammo : Armory::AmmoTypes)
    {
        const int Count = Draft.AmmoBins(Region, Ammo);
        if (!Count) continue;
        const FString Name = FString::Printf(TEXT("%s ammo"), MechLabUI::AmmoId(Ammo));
        const auto Bin = MechLabUI::Button(FOnClicked::CreateLambda([this, Region, Ammo]()
        {
            Section = Region;
            Tab = EWarehouseTab::Ammo;
            EnsureActiveSocket();
            TryDrop(FItem::Bin(Ammo, Region), {ETarget::Warehouse}, EDropAction::Place);
            return MechLabUI::FocusPage(*this);
        }), MechLabUI::Control, MechLabUI::Label(FString::Printf(TEXT("%s  ×%d"), *Name, Count), 9, MechLabUI::Bright, false, true), FMargin(5, 2),
        FOnDragDetected::CreateLambda([this, Region, Ammo, Name](const FGeometry&, const FPointerEvent& Pointer)
            { return Begin(AsShared(), FItem::Bin(Ammo, Region), Name, Pointer); }));
        Bin->SetTag(FName(*FString::Printf(TEXT("Lab.Bin.%s.%s"), MechLabUI::RegionId(Region), MechLabUI::AmmoId(Ammo))));
        Bin->SetToolTipText(FText::FromString(FString::Printf(TEXT("%d rounds per bin. Drag to another section to transfer. Click or drop outside the mech layout to remove one."), Draft.BinCapacity(Ammo))));
        Body->AddSlot().AutoHeight().Padding(3, 1)[Bin];
    }
    // These fitted chassis components stay in place when the hardpoint layout changes.
    const auto FixedItem = [&Body](const TCHAR* Name)
    {
        const auto Row = MechLabUI::Fill(MechLabUI::Header, FMargin(5, 3), MechLabUI::Label(Name, 9, MechLabUI::Muted, false, true));
        Body->AddSlot().AutoHeight().Padding(3, 1)[Row];
        return Row;
    };
    if (Region == ERegion::Hull)
    {
        const auto Engine = Draft.GetEngine();
        const FString Name = FString::Printf(TEXT("%s %d engine"), MechLabUI::EngineName(Engine.Type), Engine.Rating);
        const int SideSlots = Armory::EngineSideSlots(Engine.Type);
        const FText EngineTip = FText::FromString(Engine.Type == Armory::EEngineType::Standard ?
            FString(TEXT("The engine occupies only the center torso.")) :
            FString::Printf(TEXT("Slots per side torso: %d. Losing one side costs 20%% top speed and half the engine's cooling. Losing both destroys the mech."), SideSlots));
        if (Draft.Chassis().FixedEngine) FixedItem(*Name)->SetToolTipText(EngineTip);
        else
        {
            const auto Button = MechLabUI::Button(FOnClicked::CreateLambda([this]
                { Tab = EWarehouseTab::Engines; SelectSection(ERegion::Hull); return MechLabUI::FocusPage(*this); }),
                MechLabUI::Control, MechLabUI::Label(Name, 10, MechLabUI::Cyan, true, true), FMargin(5, 3));
            Button->SetTag(TEXT("Lab.Engine.Installed"));
            Button->SetToolTipText(EngineTip);
            Body->AddSlot().AutoHeight().Padding(3, 1)[Button];
        }
    }
    const auto InstalledUtility = [this, Region, &Body](EItem Type, int Count, const TCHAR* Name, const TCHAR* Id)
    {
        if (!Count) return;
        const auto Item = FItem::Utility(Type, Region);
        const auto Row = MechLabUI::Button(FOnClicked::CreateLambda([this, Item]
        {
            TryDrop(Item, {ETarget::Warehouse}, EDropAction::Place);
            return MechLabUI::FocusPage(*this);
        }), MechLabUI::Control, MechLabUI::Label(FString::Printf(TEXT("%s  ×%d"), Name, Count), 10, MechLabUI::Bright), FMargin(5, 3),
        FOnDragDetected::CreateLambda([this, Item, Name](const FGeometry&, const FPointerEvent& Pointer)
            { return Begin(AsShared(), Item, Name, Pointer); }));
        Row->SetTag(FName(*FString::Printf(TEXT("Lab.%s.%s.Remove"), Id, MechLabUI::RegionId(Region))));
        Row->SetToolTipText(FText::FromString(TEXT("Click to remove one, or drag to another section.")));
        Body->AddSlot().AutoHeight().Padding(3, 1)[Row];
    };
    InstalledUtility(EItem::JumpJet, Draft.JumpJetLayout()[Index], TEXT("Jump jet"), TEXT("Jets"));
    InstalledUtility(EItem::HeatSink, Space.ExternalSinks[Index], Draft.UsesDoubleSinks() ? TEXT("Double heat sink") : TEXT("Heat sink"), TEXT("Sinks"));
    if (Region == ERegion::Hull)
    {
        FixedItem(*FString::Printf(TEXT("%d integral engine sinks"), Draft.GetEngine().IntegralSinks()));
        if (Draft.EngineSinkBays() > 0)
        {
            const auto BayButton = [this](int Delta, const TCHAR* Title)
            {
                const auto Button = MechLabUI::Button(FOnClicked::CreateLambda([this, Delta]
                {
                    if (Draft.SetSinkLayout(Space.ExternalSinks, Space.EngineMountedSinks + Delta)) RefreshFit(true);
                    return MechLabUI::FocusPage(*this);
                }), MechLabUI::Control, MechLabUI::Label(Title, 11, MechLabUI::Bright));
                Button->SetEnabled(Delta < 0 ? Space.EngineMountedSinks > 0 : Space.EngineMountedSinks < Draft.EngineSinkBays());
                return Button;
            };
            Body->AddSlot().AutoHeight().Padding(3, 2)[SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[MechLabUI::Label(
                    FString::Printf(TEXT("Sink bay  %d / %d"), Space.EngineMountedSinks, Draft.EngineSinkBays()), 9, MechLabUI::Bright)]
                + SHorizontalBox::Slot().AutoWidth()[BayButton(-1, TEXT("−"))]
                + SHorizontalBox::Slot().AutoWidth()[BayButton(1, TEXT("+"))]];
        }
    }
    for (std::size_t I = 0; I < Draft.Chassis().EquipmentCount; ++I)
    {
        const auto& Item = Draft.Chassis().Equipment[I];
        if (!Item.JumpJets && Item.Section == Region) FixedItem(UTF8_TO_TCHAR(Item.Name));
    }
    if (Free > 0)
    {
        // Individual critical slots inside one location are interchangeable. This area selects their section.
        const auto OpenSlots = SNew(SVerticalBox);
        for (int Slot = 0; Slot < Free; ++Slot)
        {
            const auto Line = SNew(SBox).HeightOverride(8.f)[MechLabUI::Fill(MechLabUI::Panel, FMargin(0), SNullWidget::NullWidget)];
            OpenSlots->AddSlot().AutoHeight().Padding(0, 0, 0, 1)[Line];
        }
        const auto EmptyArea = MechLabUI::Button(Select, MechLabUI::Header, OpenSlots, FMargin(2, 1));
        EmptyArea->SetToolTipText(FText::FromString(FString::Printf(TEXT("%d open critical slots in %s. Select the section or drop equipment here."), Free, MechLabUI::RegionName(Region))));
        Body->AddSlot().AutoHeight().Padding(3, 2)[EmptyArea];
    }
    const bool bSideTorso = Region == ERegion::LeftTorso || Region == ERegion::RightTorso;
    const float MinHeight = bSideTorso ? 266.f : Region == ERegion::Cockpit ? 147.f : 0.f;
    return WithDropTarget({ETarget::Section, Region}, SNew(SBorder).BorderImage(MechLabUI::Brush()).Padding(1)
        .BorderBackgroundColor_Lambda([this, Region]() { return Section == Region ? MechLabUI::Cyan : MechLabUI::Edge; })
        [MechLabUI::Fill(MechLabUI::Panel, FMargin(0, 0, 0, 2), SNew(SBox).MinDesiredHeight(MinHeight).VAlign(VAlign_Top)[Body])]);
}

TSharedRef<SWidget> SRangeMechLab::MakeWarehouse()
{
    using namespace RangeLabDrag;
    const auto Contents = SNew(SVerticalBox);
    const auto Title = MechLabUI::Fill(MechLabUI::Header, FMargin(9, 6), MechLabUI::Label(TEXT("WAREHOUSE"), 15, MechLabUI::Bright, true));
    Title->SetTag(TEXT("Lab.Warehouse.Return"));
    Title->SetToolTipText(FText::FromString(TEXT("Drop a fitted item here to remove it.")));
    Contents->AddSlot().AutoHeight()[Title];
    const auto MakeTab = [this](EWarehouseTab Mode, const TCHAR* Name, const TCHAR* WidgetTag)
    {
        const auto Control = MechLabUI::Button(FOnClicked::CreateLambda([this, Mode]()
        {
            ResetWeaponPlacement();
            bExplicitMount = false;
            Tab = Mode;
            RefreshWarehouse();
            return MechLabUI::FocusPage(*this);
        }), Tab == Mode ? MechLabUI::Selected : MechLabUI::Control,
        MechLabUI::Label(Name, 9, MechLabUI::Bright, true), FMargin(2, 4));
        Control->SetTag(WidgetTag);
        return Control;
    };
    const auto Tabs = SNew(SHorizontalBox);
    Tabs->AddSlot().FillWidth(1.3f).Padding(0, 0, 2, 0)[MakeTab(EWarehouseTab::Equipment, TEXT("WEAPONS"), TEXT("Lab.Tab.Equipment"))];
    if (Draft.Chassis().Pods.Count)
        Tabs->AddSlot().FillWidth(1.1f).Padding(0, 0, 2, 0)[MakeTab(EWarehouseTab::Pods, TEXT("OMNIPODS"), TEXT("Lab.Tab.Pods"))];
    Tabs->AddSlot().FillWidth(.7f)[MakeTab(EWarehouseTab::Ammo, TEXT("AMMO"), TEXT("Lab.Tab.Ammo"))];
    Tabs->AddSlot().FillWidth(.9f).Padding(2, 0, 0, 0)[MakeTab(EWarehouseTab::Utilities, TEXT("GEAR"), TEXT("Lab.Tab.Gear"))];
    if (Draft.HasChassisUpgrades())
    {
        Tabs->AddSlot().FillWidth(1.f).Padding(2, 0, 0, 0)[MakeTab(EWarehouseTab::Engines, TEXT("ENGINES"), TEXT("Lab.Tab.Engines"))];
        Tabs->AddSlot().FillWidth(1.f).Padding(2, 0, 0, 0)[MakeTab(EWarehouseTab::Chassis, TEXT("CHASSIS"), TEXT("Lab.Tab.Chassis"))];
    }
    Contents->AddSlot().AutoHeight().Padding(3, 3)[Tabs];
    const int32 Mount = Draft.MountIndex(Section, Socket);
    const auto Kind = Draft.MountKind(Mount);
    FString Target = Tab == EWarehouseTab::Chassis ? TEXT("Chassis upgrades") : MechLabUI::RegionName(Section);
    if (Tab == EWarehouseTab::Equipment && Kind != Armory::ESocketKind::None)
        Target += FString::Printf(TEXT("  /  %s"), *StationName(Section, Socket));
    if (PlacementItem && Tab == EWarehouseTab::Equipment)
        Contents->AddSlot().AutoHeight().Padding(4, 1, 4, 5)[MakeWeaponPlacement()];
    else
        Contents->AddSlot().AutoHeight().Padding(8, 3, 6, 5)[MechLabUI::Label(Target, 11, MechLabUI::Cyan, true, true)];

    if (Tab == EWarehouseTab::Equipment)
    {
        const auto Filter = MechLabUI::Button(FOnClicked::CreateLambda([this]()
        {
            bCompatibleOnly = !bCompatibleOnly;
            RefreshWarehouse();
            return MechLabUI::FocusPage(*this);
        }), MechLabUI::Header, MechLabUI::Label(bCompatibleOnly ? TEXT("[x]  Compatible with this mech") : TEXT("[  ]  Compatible with this mech"), 10, MechLabUI::Bright), FMargin(5, 3));
        Filter->SetTag(TEXT("Lab.Filter.Compatible"));
        Contents->AddSlot().AutoHeight().Padding(5, 0, 5, 5)[Filter];
    }
    const auto List = SAssignNew(WarehouseList, SScrollBox).ScrollBarThickness(FVector2f(6.f, 6.f))
        .ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll);
    Contents->AddSlot().FillHeight(1.f).Padding(5, 0, 5, 5)[List];
    if (Tab == EWarehouseTab::Chassis)
    {
        const auto Group = [&List](const TCHAR* Label)
        {
            List->AddSlot().Padding(2, 6, 2, 2)[MechLabUI::Label(Label, 10, MechLabUI::Muted, true)];
        };
        const auto Option = [this, &List](const FString& Name, const FString& Detail, const TCHAR* WidgetTag, bool Selected, auto Change)
        {
            const auto Button = MechLabUI::Button(FOnClicked::CreateLambda([this, Change]
            {
                Change(Draft);
                RefreshFit(true);
                return MechLabUI::FocusPage(*this);
            }), Selected ? MechLabUI::Selected : MechLabUI::Control, MechLabUI::ValueLine(Name, Detail), FMargin(6, 3));
            Button->SetTag(FName(WidgetTag));
            List->AddSlot().Padding(0, 0, 0, 1)[Button];
        };
        Group(TEXT("ARMOR MATERIAL"));
        const TCHAR* ArmorTags[] = {TEXT("Lab.Chassis.Standard"), TEXT("Lab.Chassis.LightFerro"), TEXT("Lab.Chassis.Ferro")};
        for (const auto Material : Armory::InnerSphereArmor)
        {
            auto Fit = Draft;
            if (!Fit.SetArmorMaterial(Material.Type)) continue;
            Option(UTF8_TO_TCHAR(Fit.ArmorUpgrade().Name), FString::Printf(TEXT("%.2f t  /  %d slots"), Fit.ArmorTons(), Fit.ArmorUpgrade().Slots),
                ArmorTags[static_cast<int32>(Material.Type)], Draft.GetArmorMaterial() == Material.Type,
                [Type = Material.Type](auto& FitToEdit) { FitToEdit.SetArmorMaterial(Type); });
        }
        Group(TEXT("INTERNAL STRUCTURE"));
        Option(TEXT("Standard"), TEXT("0 slots"), TEXT("Lab.Chassis.StandardStructure"), !Draft.UsesEndo(),
            [](auto& Fit) { Fit.SetEndo(false); });
        Option(TEXT("Endo Steel"), FString::Printf(TEXT("−%g t  /  %d slots"), Draft.Chassis().MaxTons * .05, Draft.EndoSlots()),
            TEXT("Lab.Chassis.Endo"), Draft.UsesEndo(), [](auto& Fit) { Fit.SetEndo(true); });
        Group(TEXT("HEAT SINKS"));
        Option(TEXT("Single"), TEXT("1 slot each"), TEXT("Lab.Chassis.SingleSinks"), !Draft.UsesDoubleSinks(),
            [](auto& Fit) { Fit.SetDoubleSinks(false); });
        Option(TEXT("Double"), TEXT("2 external slots each"), TEXT("Lab.Chassis.DoubleSinks"), Draft.UsesDoubleSinks(),
            [](auto& Fit) { Fit.SetDoubleSinks(true); });
    }
    else if (Tab == EWarehouseTab::Utilities)
    {
        const auto Utility = [this, &List](EItem Type, const TCHAR* Name, const TCHAR* WidgetTag, const FString& Detail)
        {
            const auto Item = FItem::Utility(Type);
            const auto Row = MechLabUI::Button(FOnClicked::CreateLambda([this, Item]
            {
                TryDrop(Item, {ETarget::Section, Section}, EDropAction::Place);
                return MechLabUI::FocusPage(*this);
            }), MechLabUI::Control, SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(Name, 11, MechLabUI::Bright, true)]
                + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(Detail, 10, MechLabUI::Muted)], FMargin(7, 5),
                FOnDragDetected::CreateLambda([this, Item, Name](const FGeometry&, const FPointerEvent& Pointer)
                    { return Begin(AsShared(), Item, Name, Pointer); }));
            Row->SetTag(WidgetTag);
            Row->SetToolTipText(FText::FromString(TEXT("Click to fit in the selected section or drag to another section.")));
            List->AddSlot().Padding(0, 1)[Row];
        };
        Utility(EItem::HeatSink, Draft.UsesDoubleSinks() ? TEXT("Double heat sink") : TEXT("Single heat sink"), TEXT("Lab.Gear.Sink"),
            FString::Printf(TEXT("%s  ·  1 t"), Draft.UsesDoubleSinks() ? TEXT("2 slots") : TEXT("1 slot")));
        if (Draft.MaxJumpJets()) Utility(EItem::JumpJet, TEXT("Jump jet"), TEXT("Lab.Gear.Jet"),
            FString::Printf(TEXT("1 slot  ·  %g t  ·  %d / %d fitted"), Draft.JumpJetTons(), Draft.JumpJetCount(), Draft.MaxJumpJets()));
    }
    else if (Tab == EWarehouseTab::Engines)
    {
        List->AddSlot().Padding(2, 4)[MechLabUI::Label(FString::Printf(TEXT("Chassis rating   %d–%d"),
            FMath::Max(Draft.Chassis().MinEngineRating, Armory::InnerSphereEngines().front().Rating), Draft.Chassis().MaxEngineRating), 10, MechLabUI::Cyan, true)];
        const bool bClan = Draft.Chassis().Technology == Armory::EFaction::Clan;
        const auto AddEngines = [&](Armory::EEngineType Type)
        {
            for (const auto Engine : Armory::EnginesOfType(Type))
            {
                const auto Option = MechLabUI::Button(FOnClicked::CreateLambda([this, Engine]
                {
                    SetFittedEngine(Engine);
                    return MechLabUI::FocusPage(*this);
                }), Draft.GetEngine() == Engine ? MechLabUI::Selected : MechLabUI::Control,
                    MechLabUI::ValueLine(FString::Printf(TEXT("%s %d"), MechLabUI::EngineName(Type), Engine.Rating),
                        FString::Printf(TEXT("%g t"), Armory::EngineAssemblyTons(Engine))), FMargin(6, 3));
                Option->SetEnabled(Draft.CanInstallEngine(Engine));
                Option->SetTag(FName(*FString::Printf(TEXT("Lab.Engine.%s.%d"), UTF8_TO_TCHAR(Armory::EngineId(Type)), Engine.Rating)));
                List->AddSlot().Padding(0, 0, 0, 1)[Option];
            }
        };
        if (bClan)
        {
            AddEngines(Armory::EEngineType::ClanXL);
            AddEngines(Armory::EEngineType::Standard);
        }
        else AddEngines(Armory::EEngineType::XLR);
    }
    else if (Tab == EWarehouseTab::Pods)
    {
        for (const auto& Pod : Draft.Chassis().Pods)
        {
            if (Pod.Section != Section) continue;
            auto Candidate = Draft;
            if (!Candidate.SetPreset(Section, Pod.Preset) || !RangeNativeTimberWolf::SupportsSection(Candidate, Section)) continue;
            const bool bFitted = Pod.Preset == Draft.GetPreset(Section);
            const auto Option = MechLabUI::Button(FOnClicked::CreateLambda([this, Preset = Pod.Preset]()
            {
                SetSectionVersion(Section, Armory::PresetId(Preset));
                return MechLabUI::FocusPage(*this);
            }), bFitted ? MechLabUI::Selected : MechLabUI::Control,
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(MechLabUI::LayoutDescription(Pod), 11, MechLabUI::Bright, true, true)]
            + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(UTF8_TO_TCHAR(Pod.Sources), 9, MechLabUI::Muted, false, true)], FMargin(7, 4),
            FOnDragDetected::CreateLambda([this, Pod](const FGeometry&, const FPointerEvent& Pointer)
                { return Begin(AsShared(), FItem::Pod(Pod), FString::Printf(TEXT("%s OmniPod / %s"),
                    MechLabUI::RegionName(Pod.Section), UTF8_TO_TCHAR(Armory::PresetId(Pod.Preset))), Pointer); }));
            Option->SetTag(FName(*FString::Printf(TEXT("Lab.Warehouse.Pod.%s.%s"), MechLabUI::RegionId(Pod.Section), UTF8_TO_TCHAR(Armory::PresetId(Pod.Preset)))));
            List->AddSlot().Padding(0, 0, 0, 2)[Option];
            if (bFitted) List->ScrollDescendantIntoView(Option, false);
        }
        if (!Draft.HasPods(Section))
            List->AddSlot()[MechLabUI::Label(TEXT("This section has no swappable OmniPods."), 10, MechLabUI::Muted, false, true)];
    }
    else if (Tab == EWarehouseTab::Ammo)
    {
        bool bHasAmmoChoices = false;
        for (const auto Ammo : Armory::AmmoTypes)
        {
            if (!Draft.OffersAmmo(Ammo)) continue;
            bHasAmmoChoices = true;
            const FString Name = FString::Printf(TEXT("%s ammo bin"), MechLabUI::AmmoId(Ammo));
            const auto Row = MechLabUI::Button(FOnClicked::CreateLambda([this, Ammo]()
            {
                TryDrop(FItem::Bin(Ammo), {ETarget::Section, Section}, EDropAction::Place);
                return MechLabUI::FocusPage(*this);
            }), MechLabUI::Control,
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(Name, 11, MechLabUI::Bright, true)]
                + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(FString::Printf(TEXT("%d rounds  /  %g t per bin"), Draft.BinCapacity(Ammo), Draft.BinTons(Ammo)), 9, MechLabUI::Muted)],
                FMargin(8, 5), FOnDragDetected::CreateLambda([this, Ammo, Name](const FGeometry&, const FPointerEvent& Pointer)
                    { return Begin(AsShared(), FItem::Bin(Ammo), Name, Pointer); }));
            Row->SetTag(FName(*FString::Printf(TEXT("Lab.Warehouse.Ammo.%s"), MechLabUI::AmmoId(Ammo))));
            Row->SetToolTipText(FText::FromString(TEXT("Drag to a highlighted section, or click to add a bin to the selected section.")));
            List->AddSlot().Padding(0, 0, 0, 2)[Row];
        }
        if (!bHasAmmoChoices)
            List->AddSlot().Padding(2, 4)[MechLabUI::Label(TEXT("This chassis has no supported ammunition."), 10, MechLabUI::Muted, false, true)];
        int Total = 0;
        for (const auto Ammo : Armory::AmmoTypes) Total += Draft.AmmoBins(Section, Ammo);
        const FString Status = Draft.AmmoBinLimit(Section) > 0
            ? FString::Printf(TEXT("%d bins installed  ·  %d slots free here"), Total, FMath::Max(0, Space.FreeBySection[MechChassis::ToIndex(Section)]))
            : FString(TEXT("This section cannot hold ammunition."));
        Contents->AddSlot().AutoHeight().Padding(7, 5)[MechLabUI::Label(Status, 10, MechLabUI::Muted, false, true)];
    }
    else
    {
        const auto AddEquipment = [this, &List, Mount](Armory::ESocketKind Family, const char* Id, int32 WeaponIndex)
        {
            const auto* Weapon = WeaponIndex == INDEX_NONE ? nullptr : Armory::LiveWeapons[WeaponIndex];
            if (RangeLargePulseStudy::IsPulse(Weapon) && !RangeLargePulseStudy::Installed()) return;
            const bool bMarked = PlacementItem ? Armory::SameId(PlacementItem->WeaponId, Id) :
                bExplicitMount && Armory::SameId(Draft.ItemIdAt(Mount), Id);
            const FString Detail = Weapon ? FString::Printf(TEXT("%d slots  ·  %g t  ·  %g m optimal"), int(Weapon->Slots), Weapon->Tons,
                Weapon->Range.Optimal()) : FString(TEXT("Automatic defense"));
            const auto Row = MechLabUI::Button(FOnClicked::CreateLambda([this, Id]()
            {
                BeginWeaponPlacement(FItem::Weapon(Id), Section, bExplicitMount ? Socket : INDEX_NONE);
                return MechLabUI::FocusPage(*this);
            }), bMarked ? MechLabUI::Selected : MechLabUI::Header,
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(MechLabUI::ItemTitle(Id) + (bMarked ? TEXT("  •") : TEXT("")), 11, MechLabUI::Bright, true, true)]
            + SVerticalBox::Slot().AutoHeight()[MechLabUI::Label(Detail, 9, MechLabUI::Muted, false, true)], FMargin(6, 4),
            FOnDragDetected::CreateLambda([this, Id](const FGeometry&, const FPointerEvent& Pointer)
                { return Begin(AsShared(), FItem::Weapon(Id), MechLabUI::ItemTitle(Id), Pointer); }));
            Row->SetTag(FName(*FString::Printf(TEXT("Lab.Warehouse.Weapon.%s"), UTF8_TO_TCHAR(Id))));
            Row->SetToolTipText(FText::FromString(TEXT("Click to see compatible mounts and preview a fit, or drag to a mount.")));
            const auto Actions = SNew(SHorizontalBox);
            Actions->AddSlot().FillWidth(1.f)[Row];
            if (Weapon)
            {
                const auto Compare = SNew(SComboButton)
                    .ButtonStyle(&MechLabUI::ButtonStyle()).ButtonColorAndOpacity(MechLabUI::Control)
                    .HasDownArrow(false).ContentPadding(FMargin(5, 3)).Cursor(EMouseCursor::Hand)
                    .Method(EPopupMethod::UseCurrentWindow).MenuPlacement(MenuPlacement_MenuRight)
                    .ToolTipText(FText::FromString(FString::Printf(TEXT("Compare %s with the selected hardpoint"), *MechLabUI::ItemTitle(Id))))
                    .OnGetMenuContent_Lambda([this, WeaponIndex, Family] { return MakeWeaponComparison(WeaponIndex, Family); })
                    .ButtonContent()[MechLabUI::Label(TEXT("Compare"), 9, MechLabUI::Cyan, true)];
                Compare->SetTag(FName(*FString::Printf(TEXT("Lab.Compare.%s"), UTF8_TO_TCHAR(Id))));
                Actions->AddSlot().AutoWidth().Padding(2, 0, 0, 0)[Compare];
            }
            List->AddSlot().Padding(0, 0, 0, 2)[Actions];
        };
        TSet<Armory::ESocketKind> ChassisHardpoints;
        if (bCompatibleOnly)
        {
            for (int32 Station = 0; Station < Armory::SocketCount; ++Station)
                ChassisHardpoints.Add(Draft.MountKind(Station));
        }
        for (const auto Family : {Armory::ESocketKind::Ballistic, Armory::ESocketKind::Energy, Armory::ESocketKind::Missile, Armory::ESocketKind::AMS})
        {
            if ((bCompatibleOnly && !ChassisHardpoints.Contains(Family)) || (Family == Armory::ESocketKind::AMS && !Draft.OffersAmmo(Armory::EAmmo::AMS))) continue;
            List->AddSlot().Padding(0, 3, 0, 1)
            [MechLabUI::Fill(MechLabUI::FamilyColor(Family), FMargin(7, 2), MechLabUI::Label(FString(MechLabUI::FamilyName(Family)).ToUpper(), 9, MechLabUI::Panel, true))];
            if (Family == Armory::ESocketKind::AMS)
                AddEquipment(Family, "AMS", INDEX_NONE);
            else for (int32 Index = 0; Index < static_cast<int32>(Armory::LiveWeapons.size()); ++Index)
            {
                const auto& Weapon = *Armory::LiveWeapons[Index];
                if (Draft.Offers(Weapon) && Armory::Accepts(Family, Weapon.Mount)) AddEquipment(Family, Weapon.Id, Index);
            }
        }
        if (!PlacementItem && Kind == Armory::ESocketKind::None)
            Contents->AddSlot().AutoHeight().Padding(7, 5)[MechLabUI::Label(TEXT("Select a weapon hardpoint on the chassis."), 10, MechLabUI::Muted, false, true)];
        else if (!PlacementItem)
        {
            const auto Clear = MechLabUI::Button(FOnClicked::CreateLambda([this]()
            {
                SetSocketWeapon(Section, Socket, nullptr);
                return MechLabUI::FocusPage(*this);
            }), MechLabUI::Control, MechLabUI::Label(TEXT("Clear hardpoint"), 10, MechLabUI::Bright));
            Clear->SetEnabled(*Draft.ItemIdAt(Mount) != 0);
            const auto MountActions = SNew(SHorizontalBox);
            if (bExplicitMount && *Draft.ItemIdAt(Mount))
            {
                const auto Move = MechLabUI::Button(FOnClicked::CreateLambda([this, Mount]()
                {
                    BeginWeaponPlacement(FItem::Weapon(Draft.ItemIdAt(Mount), Section, Socket), Section, INDEX_NONE);
                    return MechLabUI::FocusPage(*this);
                }), MechLabUI::Selected, MechLabUI::Label(TEXT("Move / swap"), 10, MechLabUI::Bright, true, true));
                Move->SetTag(TEXT("Lab.Placement.Move"));
                MountActions->AddSlot().FillWidth(1.f).Padding(0, 0, 3, 0)[Move];
            }
            MountActions->AddSlot().FillWidth(1.f)[Clear];
            Contents->AddSlot().AutoHeight().Padding(5, 1, 5, 5)[MountActions];
        }
    }
    return WithDropTarget({ETarget::Warehouse}, MechLabUI::Fill(MechLabUI::Edge, 1, MechLabUI::Fill(MechLabUI::Panel, 0, Contents)));
}

void SRangeMechLab::ResetWeaponPlacement()
{
    PlacementItem.Reset();
    CompatibleMounts.Reset();
    bReviewingMount = false;
}

bool SRangeMechLab::CancelWeaponPlacement()
{
    if (!PlacementItem) return false;
    ResetWeaponPlacement();
    bExplicitMount = false;
    RefreshWarehouse(true);
    return true;
}

void SRangeMechLab::BeginWeaponPlacement(const RangeLabDrag::FItem& Item, ERegion Region, int32 Local)
{
    using namespace RangeLabDrag;
    PlacementItem = Item;
    Tab = EWarehouseTab::Equipment;
    DropNotice.Reset();
    CompatibleMounts.Reset();
    for (const auto Part : MechChassis::AllRegions)
        for (int32 I = 0; I < Draft.MountCount(Part); ++I)
        {
            const int32 Mount = Draft.MountIndex(Part, I);
            if (Draft.IsActive(Mount) && TryDrop(Item, {ETarget::Socket, Part, I}, EDropAction::Test))
                CompatibleMounts.Add(Mount);
        }
    bReviewingMount = CompatibleMounts.Contains(Draft.MountIndex(Region, Local));
    bExplicitMount = bReviewingMount;
    if (bReviewingMount)
    {
        Section = Region;
        Socket = Local;
    }
    RefreshWarehouse(true);
}

TSharedRef<SWidget> SRangeMechLab::MakeWeaponPlacement()
{
    namespace UI = MechLabUI;
    using namespace RangeLabDrag;
    const FItem Item = PlacementItem.GetValue();
    const FString Incoming = UI::ItemTitle(Item.WeaponId);
    const auto PanelBody = SNew(SVerticalBox);
    const auto Actions = SNew(SHorizontalBox);
    const auto CancelButton = UI::Button(FOnClicked::CreateLambda([this]
    {
        CancelWeaponPlacement();
        return UI::FocusPage(*this);
    }), UI::Control, UI::Label(TEXT("Cancel"), 10, UI::Bright));
    CancelButton->SetTag(TEXT("Lab.Placement.Cancel"));
    if (bReviewingMount)
    {
        const FTarget Destination{ETarget::Socket, Section, Socket};
        const char* Outgoing = UI::EquippedId(Draft, Section, Socket);
        const bool bSwap = *Outgoing && Item.FromSection.IsSet();
        const TCHAR* Action = bSwap ? TEXT("Swap") : *Outgoing ? TEXT("Replace") :
            Item.FromSection.IsSet() ? TEXT("Move") : TEXT("Install");
        const FString Location = FString(UI::RegionName(Section)) + TEXT(" / ") + StationName(Section, Socket);
        PanelBody->AddSlot().AutoHeight()[UI::Label(Location, 10, UI::Cyan, true, true)];
        PanelBody->AddSlot().AutoHeight().Padding(0, 3)[UI::Label(
            UI::ItemTitle(Outgoing) + TEXT(" → ") + Incoming, 11, UI::Bright, true, true)];
        if (Item.FromSection.IsSet())
        {
            const auto Source = Item.FromSection.GetValue();
            const FString ReturnLine = FString(UI::RegionName(Source)) + TEXT(" / ") + StationName(Source, Item.FromSocket)
                + TEXT(" → ") + UI::ItemTitle(Outgoing);
            PanelBody->AddSlot().AutoHeight()[UI::Label(ReturnLine, 10, UI::Muted, false, true)];
        }
        auto Preview = Draft;
        int32 Resolved = INDEX_NONE;
        const bool bFits = ApplyToDraft(Preview, Item, Destination, Resolved);
        const double Tons = Preview.TotalTons();
        FString Mass = FString::Printf(TEXT("After fitting: %.2f / %d t  (%+.2f t)"), Tons, Draft.Chassis().MaxTons, Tons - Draft.TotalTons());
        if (ExceedsChassisTonnage(Preview)) Mass += FString::Printf(TEXT(" · %.2f t over"), Tons - Draft.Chassis().MaxTons);
        const bool bSlotsFit = Preview.CriticalFit().bFits;
        if (!bSlotsFit) Mass += TEXT(" · over critical slots");
        PanelBody->AddSlot().AutoHeight().Padding(0, 1, 0, 4)[UI::Label(Mass, 10,
            ExceedsChassisTonnage(Preview) || !bSlotsFit ? UI::Gold : UI::Muted, false, true)];
        const bool bChangesFit = !Armory::SameId(Outgoing, Item.WeaponId);
        const auto Confirm = UI::Button(FOnClicked::CreateLambda([this, Item, Destination]
        {
            TryDrop(Item, Destination, EDropAction::Confirm);
            return UI::FocusPage(*this);
        }), UI::Selected, UI::Label(bChangesFit ? Action : TEXT("Already fitted"), 10, UI::Bright, true, true));
        Confirm->SetTag(TEXT("Lab.Placement.Confirm"));
        Confirm->SetEnabled(bFits && bChangesFit);
        Actions->AddSlot().FillWidth(1.f).Padding(0, 0, 3, 0)[Confirm];
    }
    else
    {
        PanelBody->AddSlot().AutoHeight()[UI::Label(Incoming, 11, UI::Bright, true, true)];
        const int32 Count = CompatibleMounts.Num();
        const FString Instruction = Count == 0 ? FString(TEXT("No compatible destination on this fit.")) :
            FString::Printf(TEXT("Choose a highlighted mount (%d available)."), Count);
        PanelBody->AddSlot().AutoHeight().Padding(0, 3)[UI::Label(Instruction, 10, UI::Cyan, false, true)];
    }
    Actions->AddSlot().AutoWidth()[CancelButton];
    PanelBody->AddSlot().AutoHeight()[Actions];
    return UI::Fill(UI::Header, FMargin(7, 5), PanelBody);
}

TSharedRef<SWidget> SRangeMechLab::MakeWeaponComparison(int32 CandidateIndex, Armory::ESocketKind Family)
{
    namespace UI = MechLabUI;
    const auto& Candidate = *Armory::LiveWeapons[CandidateIndex];
    const int32 Mount = Draft.MountIndex(Section, Socket);
    const int32 Equipped = Draft.WeaponIndex(Mount);
    auto Preview = Draft;
    const bool bFits = Preview.SetWeapon(Mount, Candidate.Id);
    const auto Sheet = SNew(SVerticalBox);
    FString Location = UI::RegionName(Section);
    if (Draft.IsActive(Mount)) Location += TEXT("  /  ") + StationName(Section, Socket);
    Sheet->AddSlot().AutoHeight().Padding(10, 7)[UI::Label(Location, 12, UI::Cyan, true, true)];
    const char* Model = Candidate.Look.Mesh;
    if (bFits && Armory::SameId(Candidate.Id, Armory::LRM20.Id))
        Model = TimberWolf::RackMeshName(TimberWolf::PortForMount(Preview, Mount), Section == ERegion::LeftTorso);
    if (*Model)
    {
        const FString Name = FString(TEXT("T_")) + UTF8_TO_TCHAR(Model);
        const FString Path = FString::Printf(TEXT("/Game/Switchyard/Weapons/Portraits/%s.%s"), *Name, *Name);
        if (auto* Texture = LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
        {
            // The editor can still be building the first mip when the menu opens.
            const auto Brush = FDeferredCleanupSlateBrush::CreateBrush(Texture, FVector2D(224., 112.));
            const auto Image = SNew(SImage).Image_Lambda([Brush] { return Brush->GetSlateBrush(); });
            Image->SetTag(TEXT("Lab.Compare.Portrait"));
            Sheet->AddSlot().AutoHeight()[UI::Fill(UI::Panel, FMargin(8, 0),
                SNew(SBox).HeightOverride(112)[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[Image]])];
        }
    }

    const auto AddRow = [&Sheet](const FString& Name, const FString& Current, const FString& Proposed, bool bHeading = false)
    {
        const int32 Font = bHeading ? 9 : 11;
        const auto Row = SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.25f).Padding(0, 0, 4, 0)[UI::Label(Name, 10, UI::Muted, false, true)]
            + SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 5, 0)[UI::Label(Current, Font, UI::Bright, bHeading, true)]
            + SHorizontalBox::Slot().FillWidth(1.f)[UI::Label(Proposed, Font, UI::Cyan, true, true)];
        Sheet->AddSlot().AutoHeight()[UI::Fill(bHeading ? UI::Header : UI::Panel, FMargin(10, 3), Row)];
    };
    AddRow(TEXT(""), TEXT("ON HARDPOINT"), TEXT("CANDIDATE"), true);
    AddRow(TEXT("Weapon"), UI::ItemTitle(Draft.ItemIdAt(Mount)), UI::ItemTitle(Candidate.Id));
    FNumberFormattingOptions Numbers;
    Numbers.SetUseGrouping(false).SetMaximumFractionalDigits(2);
    const auto AddMetric = [&](const TCHAR* Name, const TCHAR* Unit, auto Read)
    {
        const auto Value = [&](int32 Index) -> FString
        {
            if (Index == INDEX_NONE) return TEXT("—");
            return FText::AsNumber(Read(TimberWolf::Weapons[Index], *Armory::LiveWeapons[Index]), &Numbers).ToString() + Unit;
        };
        AddRow(Name, Value(Equipped), Value(CandidateIndex));
    };
    AddMetric(TEXT("Weapon mass"), TEXT(" t"), [](const auto&, const auto& Def) { return Def.Tons; });
    AddMetric(TEXT("Critical slots"), TEXT(""), [](const auto&, const auto& Def) { return Def.Slots; });
    AddMetric(TEXT("Damage / shot"), TEXT(""), [](const auto&, const auto& Def) { return Def.DamagePerPull(); });
    AddMetric(TEXT("Heat / shot"), TEXT(""), [](const auto& Spec, const auto&) { return Spec.InstalledHeat(); });
    AddMetric(TEXT("Recycle"), TEXT(" s"), [](const auto& Spec, const auto&) { return Spec.Cooldown; });
    if (TimberWolf::Weapons[CandidateIndex].Burn > 0. || (Equipped != INDEX_NONE && TimberWolf::Weapons[Equipped].Burn > 0.))
        AddMetric(TEXT("Beam duration"), TEXT(" s"), [](const auto& Spec, const auto&) { return Spec.Burn; });
    AddMetric(TEXT("Optimal range"), TEXT(" m"), [](const auto& Spec, const auto&) { return Spec.OptimalMeters; });
    AddMetric(TEXT("Max range"), TEXT(" m"), [](const auto& Spec, const auto&) { return Spec.MaxMeters; });

    const bool bOverweight = bFits && ExceedsChassisTonnage(Preview);
    const bool bOverSlots = bFits && !Preview.CriticalFit().bFits;
    FString FitInfo;
    if (bFits)
    {
        const double Tons = Preview.TotalTons();
        const double Free = Preview.Chassis().MaxTons - Tons;
        FitInfo = FString::Printf(TEXT("%.2f / %d t"), Tons, Preview.Chassis().MaxTons);
        if (Free < 0. && !bOverweight) FitInfo += TEXT("   ·   Factory fit");
        else FitInfo += FString::Printf(TEXT("   ·   %.2f t %s"), FMath::Abs(Free), bOverweight ? TEXT("over limit") : TEXT("free"));
        if (bOverSlots) FitInfo += TEXT("\nRequires more critical space.");
    }
    else FitInfo = FString::Printf(TEXT("Requires a %s hardpoint."), *FString(UI::FamilyName(Family)).ToLower());
    const auto Mass = UI::Label(FitInfo, 11, bOverweight || bOverSlots || !bFits ? UI::Gold : UI::Bright, true, true);
    Mass->SetTag(TEXT("Lab.Compare.ProjectedMass"));
    const auto FitButton = UI::Button(FOnClicked::CreateLambda([this, Id = Candidate.Id, Target = Section, Local = Socket]()
    {
        FSlateApplication::Get().DismissAllMenus();
        TryDrop(RangeLabDrag::FItem::Weapon(Id), {RangeLabDrag::ETarget::Socket, Target, Local}, EDropAction::Confirm);
        return UI::FocusPage(*this);
    }), UI::Selected, UI::Label(Equipped == CandidateIndex ? TEXT("Already fitted") : TEXT("Fit to draft"), 11, UI::Bright, true), FMargin(10, 6));
    FitButton->SetEnabled(bFits && Equipped != CandidateIndex);
    FitButton->SetTag(TEXT("Lab.Compare.Fit"));
    const auto Panel = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [SNew(SBox).MaxDesiredHeight(445)[SNew(SScrollBox) + SScrollBox::Slot()[Sheet]]]
        + SVerticalBox::Slot().AutoHeight().Padding(10, 7)[Mass]
        + SVerticalBox::Slot().AutoHeight().Padding(8, 0, 8, 8)[FitButton];
    return SNew(SBox).WidthOverride(312)[UI::Fill(UI::Edge, 1, UI::Fill(UI::Panel, 0, Panel))];
}

TSharedRef<SWidget> SRangeMechLab::MakeFitStats()
{
    const auto Stats = SNew(SVerticalBox);
    Stats->AddSlot().AutoHeight()[MechLabUI::Fill(MechLabUI::Header, FMargin(8, 3), MechLabUI::Label(TEXT("LOADOUT STATS"), 10, MechLabUI::Bright, true))];
    const auto AddStat = [&Stats](const TCHAR* Name, TAttribute<FText> Value)
    {
        Stats->AddSlot().AutoHeight().Padding(8, 2)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[MechLabUI::Label(Name, 9, MechLabUI::Muted, false, true)]
            + SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0).VAlign(VAlign_Center)
            [SNew(STextBlock).ColorAndOpacity(MechLabUI::Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11)).Text(Value)]
        ];
    };
    AddStat(TEXT("Total mass"), TAttribute<FText>::CreateLambda([this]()
        { return FText::FromString(FString::Printf(TEXT("%.2f / %d t"), Draft.TotalTons(), Draft.Chassis().MaxTons)); }));
    AddStat(TEXT("Armor"), TAttribute<FText>::CreateLambda([this]()
        { return FText::FromString(FString::Printf(TEXT("%.2f t"), Draft.ArmorTons())); }));
    AddStat(TEXT("Weapons / ammunition"), TAttribute<FText>::CreateLambda([this]()
        { return FText::FromString(FString::Printf(TEXT("%g / %g t"), Draft.WeaponTons(), Draft.AmmoTons())); }));
    AddStat(TEXT("Engine / fixed equipment"), TAttribute<FText>::CreateLambda([this]()
        { return FText::FromString(FString::Printf(TEXT("%g / %g t"), Armory::EngineAssemblyTons(Draft.GetEngine()), Draft.FixedTons())); }));
    AddStat(TEXT("Critical slots"), TAttribute<FText>::CreateLambda([this]()
    {
        return FText::FromString(FString::Printf(TEXT("%d free"), Space.FreeSlots));
    }));
    AddStat(TEXT("Shared armor / structure slots"), TAttribute<FText>::CreateLambda([this]
        { return FText::AsNumber(Draft.ArmorUpgrade().Slots + (Draft.UsesEndo() ? Draft.EndoSlots() : 0)); }));
    return MechLabUI::Fill(MechLabUI::Edge, 1, MechLabUI::Fill(MechLabUI::Panel, 0, Stats));
}

TSharedRef<SWidget> SRangeMechLab::MakeFooter()
{
    const auto Preview = MechLabUI::Button(FOnClicked::CreateLambda([this]
    {
        bShowPreview = !bShowPreview;
        return MechLabUI::FocusPage(*this);
    }), MechLabUI::Control, SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).ColorAndOpacity(MechLabUI::Cyan)
        .Text_Lambda([this] { return FText::FromString(bShowPreview ? TEXT("Expand layout") : TEXT("Inspect mech")); }));
    Preview->SetTag(TEXT("Lab.TogglePreview"));
    const auto Revert = MechLabUI::Button(FOnClicked::CreateSP(this, &SRangeMechLab::RevertSection), MechLabUI::Control, MechLabUI::Label(TEXT("Revert section"), 11, MechLabUI::Bright));
    Revert->SetEnabled(TAttribute<bool>::CreateLambda([this]() { return IsSectionModified(Section); }));
    const auto Strip = MechLabUI::Button(FOnClicked::CreateLambda([this]
    {
        Draft.StripEquipment();
        RefreshFit();
        return FReply::Handled();
    }), MechLabUI::Control, MechLabUI::Label(TEXT("Strip weapons"), 11, MechLabUI::Bright));
    Strip->SetTag(TEXT("Lab.Strip"));
    Strip->SetToolTipText(FText::FromString(TEXT("Remove all weapons, AMS and ammunition from the draft.")));
    Strip->SetEnabled(TAttribute<bool>::CreateLambda([this] { return Draft.WeaponTons() > 0. || Draft.AmmoTons() > 0.; }));
    const auto ApplyButton = MechLabUI::Button(FOnClicked::CreateLambda([this]() { ApplyDraft(); return FReply::Handled(); }), MechLabUI::Gold,
        MechLabUI::Label(TEXT("APPLY & REARM"), 11, MechLabUI::Panel, true), FMargin(15, 5));
    ApplyButton->SetTag(TEXT("Lab.Apply"));
    ApplyButton->SetEnabled(TAttribute<bool>::CreateLambda([this] { return !bReviewingMount && Draft.IsDeployable() && RangeLargePulseStudy::CanPresent(Draft); }));
    return MechLabUI::Fill(MechLabUI::Panel, 5, SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 3, 0)[Preview]
        + SHorizontalBox::Slot().AutoWidth()[Revert]
        + SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0)
        [MechLabUI::Button(FOnClicked::CreateLambda([this]() { RestoreStarterFit(); return FReply::Handled(); }), MechLabUI::Control, MechLabUI::Label(TEXT("Restore starter fit"), 11, MechLabUI::Bright))]
        + SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0)[Strip]
        + SHorizontalBox::Slot().FillWidth(1.f).Padding(12, 0).VAlign(VAlign_Center)
        [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).AutoWrapText(true)
            .ColorAndOpacity_Lambda([this]() { return FSlateColor(bPromptToApply || !DropNotice.IsEmpty() ? MechLabUI::Gold : MechLabUI::Muted); })
            .Text_Lambda([this]()
            {
                if (bReviewingMount) return FText::FromString(TEXT("Review the proposed fit in the warehouse."));
                if (!RangeLargePulseStudy::CanPresent(Draft))
                    return FText::FromString(TEXT("Install the October 2017 large pulse assets or remove those weapons."));
                if (!DropNotice.IsEmpty()) return FText::FromString(DropNotice);
                if (!Draft.Chassis().TrainingOnly && !Space.bFits)
                {
                    for (const auto Place : MechChassis::AllRegions)
                    {
                        const int Available = Space.FreeBySection[MechChassis::ToIndex(Place)];
                        if (Available < 0) return FText::FromString(FString::Printf(TEXT("%s needs %d more critical slots."), MechLabUI::RegionName(Place), -Available));
                    }
                    if (Draft.GetSinkCount() < 10) return FText::FromString(FString::Printf(TEXT("Fit %d more heat sinks to deploy."), 10 - Draft.GetSinkCount()));
                    return FText::FromString(FString::Printf(TEXT("Armor and structure need %d more shared slots."), FMath::Max(0, -Space.FreeSlots)));
                }
                if (!Draft.Chassis().TrainingOnly && ExceedsChassisTonnage(Draft))
                {
                    const double Excess = Draft.TotalTons() - Draft.Chassis().MaxTons;
                    return FText::FromString(InitialFit.IsDeployable() ? FString::Printf(TEXT("Remove %.2f t to deploy."), Excess) :
                        FString::Printf(TEXT("Saved fit is %.2f t over. Reduce mass to deploy."), Excess));
                }
                const int32 Count = ModifiedSectionCount();
                if (Count && bPromptToApply)
                    return FText::FromString(TEXT("Apply & rearm to enter with this fit, or cancel edits."));
                return FText::FromString(Count ? FString::Printf(TEXT("%d %s edited"), Count, Count == 1 ? TEXT("section") : TEXT("sections")) :
                    FString(TEXT("Choose a weapon or a mount to begin fitting.")));
            })]
        + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 3, 0)
        [MechLabUI::Button(FOnClicked::CreateLambda([this]() { CancelDraft(); return FReply::Handled(); }), MechLabUI::Control, MechLabUI::Label(TEXT("Cancel"), 11, MechLabUI::Bright), FMargin(15, 5))]
        + SHorizontalBox::Slot().AutoWidth()
        [ApplyButton]);
}

void SRangeMechLab::RefreshWarehouse(bool bKeepScroll)
{
    if (!Warehouse) return;
    const float Offset = bKeepScroll && WarehouseList ? WarehouseList->GetScrollOffset() : 0.f;
    Warehouse->SetContent(MakeWarehouse());
    if (bKeepScroll) WarehouseList->SetScrollOffset(Offset);
}

void SRangeMechLab::RefreshSection(ERegion Region)
{
    Cards[MechChassis::ToIndex(Region)]->SetContent(MakeSectionCard(Region));
}

void SRangeMechLab::NotifyDraftChanged()
{
    const bool bOverweight = ExceedsChassisTonnage(Draft);
    const bool bCrossedLimit = bOverweight && !bWasOverweight;
    bWasOverweight = bOverweight;
    if (bCrossedLimit && WorldContext.IsValid())
        RangeClassicAudio::PlayReaction(WorldContext.Get(), TEXT("Overweight"));
    DraftChanged.ExecuteIfBound(Draft);
}

void SRangeMechLab::RefreshFit(bool bKeepScroll)
{
    Space = Draft.CriticalFit();
    ResetWeaponPlacement();
    NotifyDraftChanged();
    DropNotice.Reset();
    bPromptToApply = false;
    EnsureActiveSocket();
    for (const auto Region : MechChassis::AllRegions) RefreshSection(Region);
    RefreshWarehouse(bKeepScroll);
}

TSharedRef<SWidget> SRangeMechLab::WithDropTarget(const RangeLabDrag::FTarget& Target, const TSharedRef<SWidget>& Content)
{
    return RangeLabDrag::DropZone(AsShared(), Target.Kind,
        [this, Target](const RangeLabDrag::FItem& Item, bool bCommit) { return TryDrop(Item, Target, bCommit ? EDropAction::Place : EDropAction::Test); }, Content);
}

TSharedRef<SWidget> SRangeMechLab::WithOutsideDropTarget(const TSharedRef<SWidget>& Content, TAttribute<bool> Active)
{
    return RangeLabDrag::DropZone(AsShared(), RangeLabDrag::ETarget::OutsideMech,
        [WeakLab = TWeakPtr<SRangeMechLab>(SharedThis(this))](const RangeLabDrag::FItem& Item, bool bCommit)
        {
            const auto Lab = WeakLab.Pin();
            return Lab && Lab->TryDrop(Item, {RangeLabDrag::ETarget::OutsideMech}, bCommit ? EDropAction::Place : EDropAction::Test);
        }, Content, MoveTemp(Active));
}

bool SRangeMechLab::TryDrop(const RangeLabDrag::FItem& Item, const RangeLabDrag::FTarget& Target, EDropAction Action)
{
    using namespace RangeLabDrag;
    auto Candidate = Draft;
    int32 ChosenSocket = INDEX_NONE;
    const bool bValid = ApplyToDraft(Candidate, Item, Target, ChosenSocket);
    if (Action == EDropAction::Test) return bValid;
    if (!bValid)
    {
        bPromptToApply = false;
        switch (Item.Kind)
        {
        case EItem::JumpJet: DropNotice = FString::Printf(TEXT("Jump jets need a free torso or leg slot. %d of %d jets fitted."), Draft.JumpJetCount(), Draft.MaxJumpJets()); break;
        case EItem::HeatSink: DropNotice = FString::Printf(TEXT("Choose a section with %d free critical slots for this heat sink."), Draft.UsesDoubleSinks() ? 2 : 1); break;
        case EItem::Weapon: DropNotice = TEXT("Choose another compatible weapon hardpoint."); break;
        case EItem::OmniPod: DropNotice = TEXT("Choose the matching chassis section for this OmniPod."); break;
        case EItem::Ammo: DropNotice = TEXT("Choose a different section with room for an ammo bin."); break;
        }
        return false;
    }
    if (Item.Kind == EItem::Weapon && ChosenSocket != INDEX_NONE && Action == EDropAction::Place &&
        *MechLabUI::EquippedId(Draft, Target.Section, ChosenSocket))
    {
        BeginWeaponPlacement(Item, Target.Section, ChosenSocket);
        return true;
    }
    Draft = Candidate;
    if (Target.Kind == ETarget::Section || Target.Kind == ETarget::Socket)
    {
        Section = Target.Section;
        if (ChosenSocket != INDEX_NONE) Socket = ChosenSocket;
    }
    if (Item.Kind == EItem::Ammo) RestoreMatchingAmmoPolicy(Item.Ammo);
    RefreshFit(true);
    return true;
}

void SRangeMechLab::RestoreMatchingAmmoPolicy(Armory::EAmmo Ammo)
{
    if (Draft.AmmoIsAutomatic(Ammo) == InitialFit.AmmoIsAutomatic(Ammo)) return;
    auto Restored = Draft;
    if (!Restored.RestoreAmmoPolicy(Ammo, InitialFit)) return;
    for (const auto Region : MechChassis::AllRegions)
        if (Restored.AmmoBins(Region, Ammo) != Draft.AmmoBins(Region, Ammo)) return;
    Draft = Restored;
}

void SRangeMechLab::EnsureActiveSocket()
{
    if (Draft.IsActive(Draft.MountIndex(Section, Socket))) return;
    bExplicitMount = false;
    Socket = INDEX_NONE;
    for (int32 Local = 0; Local < Draft.MountCount(Section); ++Local)
    {
        if (Draft.IsActive(Draft.MountIndex(Section, Local)))
        {
            Socket = Local;
            break;
        }
    }
}

void SRangeMechLab::SelectSection(ERegion Region)
{
    if (MechChassis::ToIndex(Region) >= MechChassis::RegionCount) return;
    ResetWeaponPlacement();
    bExplicitMount = false;
    DropNotice.Reset();
    Section = Region;
    Socket = INDEX_NONE;
    EnsureActiveSocket();
    RefreshWarehouse();
}

bool SRangeMechLab::SetSectionVersion(ERegion Region, const char* VersionId)
{
    if (!VersionId || MechChassis::ToIndex(Region) >= MechChassis::RegionCount) return false;
    const auto Preset = Armory::PresetFromId(VersionId);
    if (!Preset || Armory::LayoutFor(Region, *Preset).Preset == Armory::EPreset::Invalid) return false;
    if (Draft.GetPreset(Region) == *Preset) return true;
    auto Candidate = Draft;
    if (!Candidate.SetPreset(Region, *Preset) || !RangeNativeTimberWolf::SupportsSection(Candidate, Region)) return false;
    Draft = Candidate;
    RefreshFit();
    return true;
}

bool SRangeMechLab::SetSocketWeapon(ERegion Region, int32 Local, const char* WeaponId)
{
    if (MechChassis::ToIndex(Region) >= MechChassis::RegionCount) return false;
    const int32 Physical = Draft.MountIndex(Region, Local);
    if (!Draft.IsActive(Physical) || !Draft.SetWeapon(Physical, WeaponId)) return false;
    RefreshFit(true);
    return true;
}

bool SRangeMechLab::SetArmorFacing(ERegion Region, bool bRear, int32 Points)
{
    if (bRear && !MechChassis::HasSeparateRearArmor(Region)) return false;
    if (!Draft.SetArmor(Region, bRear ? Draft.Armor(Region) : Points, bRear ? Points : Draft.Armor(Region, true))) return false;
    if (Section != Region || PlacementItem) SelectSection(Region);
    // The slider holds pointer capture while moving. Bound labels and totals update without rebuilding the widget.
    DropNotice.Reset();
    bPromptToApply = false;
    NotifyDraftChanged();
    return true;
}

bool SRangeMechLab::SetFittedEngine(Armory::FEngine Engine)
{
    if (!Draft.SetEngine(Engine)) return false;
    RefreshFit(true);
    return true;
}

bool SRangeMechLab::IsSectionModified(ERegion Region) const
{
    return Armory::SectionDiffers(Draft, InitialFit, Region);
}

int32 SRangeMechLab::ModifiedSectionCount() const
{
    int32 Count = 0;
    for (const auto Region : MechChassis::AllRegions)
        if (IsSectionModified(Region)) ++Count;
    return Count;
}

FReply SRangeMechLab::RevertSection()
{
    if (Draft.RestoreSection(Section, InitialFit)) RefreshFit();
    else DropNotice = TEXT("This section cannot restore its installed fit with the current ammunition layout.");
    return FReply::Handled();
}

void SRangeMechLab::RestoreStarterFit()
{
    Draft = StarterFit;
    RefreshFit();
}

void SRangeMechLab::OpenOwnedFit(const Armory::FLoadout& Installed, const Armory::FLoadout& Working, const Armory::FLoadout& Starter)
{
    bExplicitMount = false;
    InitialFit = Installed;
    Draft = Working;
    bWasOverweight = ExceedsChassisTonnage(Draft);
    StarterFit = Starter;
    Draft.KeepSinkLocations();
    InitialFit.KeepSinkLocations();
    StarterFit.KeepSinkLocations();
    if ((Tab == EWarehouseTab::Pods && !Draft.Chassis().Pods.Count) ||
        ((Tab == EWarehouseTab::Engines || Tab == EWarehouseTab::Chassis) && !Draft.HasChassisUpgrades())) Tab = EWarehouseTab::Equipment;
    RefreshFit();
}

void SRangeMechLab::PromptToApply()
{
    bPromptToApply = HasPendingChanges();
}

bool SRangeMechLab::ApplyDraft()
{
    if (bReviewingMount || !Draft.IsDeployable() || !Apply.IsBound()) return false;
    // Either delegate may synchronously remove this widget from the viewport.
    const Armory::FLoadout Committed = Draft;
    const FOnApplyRangeLoadout Handler = Apply;
    Handler.Execute(Committed);
    return true;
}

void SRangeMechLab::CancelDraft()
{
    Draft = InitialFit;
    bWasOverweight = ExceedsChassisTonnage(Draft);
    RefreshFit();
    const FSimpleDelegate Handler = Cancel;
    Handler.ExecuteIfBound();
}

FReply SRangeMechLab::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (Event.GetKey() == EKeys::Escape && !Event.IsRepeat() && CancelWeaponPlacement()) return FReply::Handled();
    if ((Event.GetKey() == EKeys::Escape || Event.GetKey().IsMouseButton() || !IsTyping()) &&
        (RangeKeyBindings::MatchesAction(TEXT("PauseRange"), Event) || RangeKeyBindings::MatchesAction(TEXT("MechLab"), Event)))
    {
        if (!Event.IsRepeat()) CancelDraft();
        return FReply::Handled();
    }
    return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
}
