#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/InputChord.h"

struct FKeyEvent;
struct FPointerEvent;
class FModifierKeysState;
class UPlayerInput;

namespace RangeKeyBindings
{
struct FControl
{
    FName Id;
    const TCHAR* Label;
    const TCHAR* Section;
    uint8 Contexts;
    FName Axis = NAME_None;
    float Scale = 0.f;
};

using FLayout = TMap<FName, TArray<FInputChord>>;

TConstArrayView<FControl> Catalog();
const FLayout& Defaults();
const FLayout& Current();
void SaveChanges(const FLayout& Original, const FLayout& Draft, UPlayerInput* LocalInput);
void ApplyTo(UPlayerInput& Input);
FString ChordLabel(const FInputChord& Chord, bool bLong = false);
FString ActionLabel(FName Action);
FString AxisLabel(FName Axis, float Scale);
bool MatchesAction(FName Action, const FKeyEvent& Event);
bool MatchesAction(FName Action, const FPointerEvent& Event);
FInputChord MakeChord(FKey Key, const FModifierKeysState& Modifiers);
bool IsDigitalKey(const FKey& Key);
}
