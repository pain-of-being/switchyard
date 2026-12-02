#include "RangeMechLabDrag.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/DragAndDrop.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace RangeLabDrag
{
FItem FItem::Utility(EItem Kind, TOptional<MechChassis::ERegion> Section)
{
    FItem Item{Kind};
    Item.FromSection = Section;
    return Item;
}

FItem FItem::Weapon(const char* Id, TOptional<MechChassis::ERegion> Section, int32 Socket)
{
    FItem Item{EItem::Weapon};
    Item.WeaponId = Id;
    Item.FromSection = Section;
    Item.FromSocket = Socket;
    return Item;
}

FItem FItem::Pod(const Armory::FPodLayout& Layout)
{
    FItem Item{EItem::OmniPod};
    Item.Preset = Layout.Preset;
    Item.FromSection = Layout.Section;
    return Item;
}

FItem FItem::Bin(Armory::EAmmo Type, TOptional<MechChassis::ERegion> Section)
{
    FItem Item{EItem::Ammo};
    Item.Ammo = Type;
    Item.FromSection = Section;
    return Item;
}

bool ApplyToDraft(Armory::FLoadout& Fit, const FItem& Item, const FTarget& Target, int32& ChosenSocket)
{
    const bool bRemove = Target.Kind == ETarget::Warehouse || Target.Kind == ETarget::OutsideMech;
    if (Item.Kind == EItem::OmniPod)
        return Target.Kind == ETarget::Section && Item.FromSection == Target.Section && Fit.SetPreset(Target.Section, Item.Preset);

    if (bRemove && !Item.FromSection.IsSet()) return false;
    if (Item.Kind == EItem::JumpJet || Item.Kind == EItem::HeatSink)
    {
        if (Target.Kind == ETarget::Socket || (!bRemove && Item.FromSection == Target.Section)) return false;
        const bool Jet = Item.Kind == EItem::JumpJet;
        const auto Space = Fit.CriticalFit();
        auto Layout = Jet ? Fit.JumpJetLayout() : Space.ExternalSinks;
        if (Item.FromSection.IsSet() && --Layout[MechChassis::ToIndex(*Item.FromSection)] < 0) return false;
        if (!bRemove)
        {
            const auto I = MechChassis::ToIndex(Target.Section);
            if (Space.FreeBySection[I] < ((!Jet && Fit.UsesDoubleSinks()) ? 2 : 1)) return false;
            ++Layout[I];
        }
        return Jet ? Fit.SetJumpJetLayout(Layout) : Fit.SetSinkLayout(Layout, Space.EngineMountedSinks);
    }
    if (Item.Kind == EItem::Ammo)
    {
        if (Target.Kind == ETarget::Socket || (!bRemove && Item.FromSection == Target.Section)) return false;
        if (Item.FromSection.IsSet())
        {
            const auto Source = Item.FromSection.GetValue();
            if (!Fit.SetAmmoBins(Source, Item.Ammo, Fit.AmmoBins(Source, Item.Ammo) - 1)) return false;
        }
        return bRemove || (Fit.CriticalFit().FreeBySection[MechChassis::ToIndex(Target.Section)] > 0 &&
            Fit.SetAmmoBins(Target.Section, Item.Ammo, Fit.AmmoBins(Target.Section, Item.Ammo) + 1));
    }

    if (!Item.WeaponId || !*Item.WeaponId) return false;
    int32 SourceMount = INDEX_NONE;
    if (Item.FromSection.IsSet())
    {
        SourceMount = Fit.MountIndex(Item.FromSection.GetValue(), Item.FromSocket);
        if (!Fit.IsActive(SourceMount) || !Armory::SameId(Fit.ItemIdAt(SourceMount), Item.WeaponId)) return false;
    }
    if (bRemove) return Fit.SetWeapon(SourceMount, nullptr);

    ChosenSocket = Target.Socket;
    if (Target.Kind == ETarget::Section)
    {
        for (int32 I = 0; I < Fit.MountCount(Target.Section); ++I)
        {
            const int32 Mount = Fit.MountIndex(Target.Section, I);
            if (Mount == SourceMount || !Fit.IsActive(Mount)) continue;
            auto Trial = Fit;
            if (!Trial.SetWeapon(Mount, Item.WeaponId)) continue;
            if (ChosenSocket == INDEX_NONE) ChosenSocket = I;
            if (!*Fit.ItemIdAt(Mount)) { ChosenSocket = I; break; }
        }
    }
    const int32 Destination = Fit.MountIndex(Target.Section, ChosenSocket);
    if (!Fit.IsActive(Destination) || SourceMount == Destination) return false;
    const char* Displaced = Fit.ItemIdAt(Destination);
    if (!Fit.SetWeapon(Destination, Item.WeaponId)) return false;
    return SourceMount == INDEX_NONE || Fit.SetWeapon(SourceMount, Displaced);
}

class FLoadoutDrag final : public FDragDropOperation
{
public:
    DRAG_DROP_OPERATOR_TYPE(FLoadoutDrag, FDragDropOperation)

    FLoadoutDrag(TSharedRef<SWidget> InOwner, const FItem& InItem, const FString& Label, FVector2D Origin)
        : Owner(InOwner), Item(InItem), Position(Origin)
    {
        bCreateNewWindow = false;
        Decorator = SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(FColor(29, 61, 72))).Padding(8, 4)
            [SNew(STextBlock).Text(FText::FromString(Label)).ColorAndOpacity(FLinearColor::White)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))];
    }

    TSharedPtr<SWidget> GetDefaultDecorator() const override { return Decorator; }
    FVector2D GetDecoratorPosition() const override { return Position + FVector2D(14, 14); }
    void OnDragged(const FDragDropEvent& Event) override { Position = Event.GetScreenSpacePosition(); }
    FCursorReply OnCursorQuery() override
    {
        return FCursorReply::Cursor(Allowed.IsValid() ? EMouseCursor::GrabHandClosed : EMouseCursor::SlashedCircle);
    }

    TWeakPtr<SWidget> Owner;
    FItem Item;
    TWeakPtr<SWidget> Allowed;

private:
    TSharedPtr<SWidget> Decorator;
    FVector2D Position;
};

FReply Begin(const TSharedRef<SWidget>& Owner, const FItem& Item, const FString& Label, const FPointerEvent& Pointer)
{
    return FReply::Handled().BeginDragDrop(MakeShared<FLoadoutDrag>(Owner, Item, Label, Pointer.GetScreenSpacePosition()));
}

class SDropZone final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SDropZone) : _Active(true) {}
        SLATE_ARGUMENT(TWeakPtr<SWidget>, Owner)
        SLATE_ARGUMENT(ETarget, Kind)
        SLATE_ARGUMENT(FTryDrop, TryDrop)
        SLATE_ATTRIBUTE(bool, Active)
        SLATE_DEFAULT_SLOT(FArguments, Content)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Owner = Args._Owner;
        Kind = Args._Kind;
        TryDrop = Args._TryDrop;
        Active = Args._Active;
        if (Kind == ETarget::OutsideMech)
        {
            ChildSlot[Args._Content.Widget];
            return;
        }
        ChildSlot
        [
            SNew(SOverlay)
            + SOverlay::Slot()[Args._Content.Widget]
            + SOverlay::Slot()
            [
                SNew(SBorder).Visibility(EVisibility::HitTestInvisible).Padding(0)
                    .BorderImage_Lambda([this]() -> const FSlateBrush*
                    {
                        const auto Operation = FSlateApplication::Get().GetDragDroppingContent();
                        if (!Operation || !Operation->IsOfType<FLoadoutDrag>()) return FCoreStyle::Get().GetBrush("NoBrush");
                        const auto Drag = StaticCastSharedPtr<FLoadoutDrag>(Operation);
                        if (!Accepts(Drag)) return FCoreStyle::Get().GetBrush("NoBrush");
                        static const FSlateRoundedBoxBrush Valid(FLinearColor::Transparent, 0.f, FLinearColor(FColor(68, 222, 244)), 2.f);
                        static const FSlateRoundedBoxBrush Invalid(FLinearColor::Transparent, 0.f, FLinearColor(FColor(253, 128, 105)), 2.f);
                        if (TryDrop(Drag->Item, false)) return &Valid;
                        if (bOver) return &Invalid;
                        return FCoreStyle::Get().GetBrush("NoBrush");
                    })
            ]
        ];
    }

    FReply OnDragOver(const FGeometry&, const FDragDropEvent& Event) override
    {
        const auto Drag = Event.GetOperationAs<FLoadoutDrag>();
        if (!Accepts(Drag)) return FReply::Unhandled();
        bOver = true;
        Drag->Allowed = TryDrop(Drag->Item, false) ? AsWeak() : TWeakPtr<SWidget>();
        return FReply::Handled();
    }

    void OnDragLeave(const FDragDropEvent& Event) override
    {
        bOver = false;
        if (const auto Drag = Event.GetOperationAs<FLoadoutDrag>())
            if (Drag->Allowed.Pin().Get() == this) Drag->Allowed.Reset();
    }

    FReply OnDrop(const FGeometry&, const FDragDropEvent& Event) override
    {
        const auto Drag = Event.GetOperationAs<FLoadoutDrag>();
        if (!Accepts(Drag)) return FReply::Unhandled();
        bOver = false;
        TryDrop(Drag->Item, true);
        return FReply::Handled();
    }

private:
    bool Accepts(const TSharedPtr<FLoadoutDrag>& Drag) const
    {
        if (!Drag || Drag->Owner != Owner || !Active.Get()) return false;
        if (Kind == ETarget::OutsideMech)
            return Drag->Item.FromSection.IsSet() && Drag->Item.Kind != EItem::OmniPod;
        return Kind != ETarget::Socket || Drag->Item.Kind == EItem::Weapon;
    }

    TWeakPtr<SWidget> Owner;
    ETarget Kind = ETarget::Section;
    FTryDrop TryDrop;
    TAttribute<bool> Active;
    bool bOver = false;
};

TSharedRef<SWidget> DropZone(const TSharedRef<SWidget>& Owner, ETarget Kind, FTryDrop TryDrop,
    const TSharedRef<SWidget>& Content, TAttribute<bool> Active)
{
    return SNew(SDropZone).Owner(Owner).Kind(Kind).TryDrop(MoveTemp(TryDrop)).Active(MoveTemp(Active))[Content];
}
}
