// Run with -RangeSmoke -RangeClassicAmbience on the locally imported 2017 map.
void FRangeSmokeCheck::StartClassicAmbience()
{
    const auto* Arena = Range.GetArena();
    const auto* Data = LoadObject<URangeCanyonAudio>(nullptr, TEXT("/Game/LocalPlaytests/ClassicAudio2017/DA_CanyonAudio.DA_CanyonAudio"));
    if (!Arena || !Data || Data->WaterTriangles.Num() < 3 || Data->GustSites.Num() != 26 || Data->Beds.Num() != 2)
    {
        UE_LOG(LogTemp, Error, TEXT("Classic ambience FAILED: local water and sound survey missing"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    const auto& Corners = Data->WaterTriangles;
    const FVector Wet = (Corners[0] + Corners[1] + Corners[2]) / 3.;
    Check(Arena->IsFootInWater(Wet) && !Arena->IsFootInWater(Wet + FVector(0, 0, 800.)),
        TEXT("a sole in the water splashes while one at bridge height stays dry"));
    const auto Device = Range.GetWorld()->GetAudioDevice();
    if (!Device.IsValid())
    {
        UE_LOG(LogTemp, Error, TEXT("Classic ambience needs an audio mixer"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    bAmbiencePreview = true;
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NeverDisableSubmixes")))
        CVar->Set(true, ECVF_SetByCode);
    Device.GetAudioDevice()->StartRecording(nullptr, 36.f);
    LaserPreviewMixerStart = Device.GetAudioDevice()->GetAudioClock();
    Controller.SetAudioListenerOverride(nullptr, FVector(27200., -111800., 900.), FRotator::ZeroRotator);
    After(2.45f, &FRangeSmokeCheck::CheckClassicAmbience);
}

void FRangeSmokeCheck::CheckClassicAmbience()
{
    const UAudioComponent* Lake = nullptr;
    const UAudioComponent* River = nullptr;
    TInlineComponentArray<UAudioComponent*> Voices(Range.GetArena());
    for (const auto* Voice : Voices)
    {
        if (Voice->GetFName() == TEXT("CanyonLake")) Lake = Voice;
        if (Voice->GetFName() == TEXT("CanyonRiver")) River = Voice;
    }
    Check(Lake && River && Lake->IsPlaying() == (AmbienceStep == 0) && River->IsPlaying() == (AmbienceStep == 1),
        TEXT("only the listener's water volume is audible"));
    UE_LOG(LogTemp, Display, TEXT("Classic water | visit %d | lake %d | river %d"), AmbienceStep,
        Lake && Lake->IsPlaying(), River && River->IsPlaying());
    if (AmbienceStep == 0) Controller.SetAudioListenerOverride(nullptr, FVector(95200., 10200., 600.), FRotator::ZeroRotator);
    else if (AmbienceStep == 1) Controller.SetAudioListenerOverride(nullptr, FVector(0., 0., 200.), FRotator::ZeroRotator);
    else
    {
        Controller.SetAudioListenerOverride(nullptr, FVector(-14477., -110606., 307.), FRotator::ZeroRotator);
        GustDeadline = Range.GetWorld()->GetTimeSeconds() + 23.;
        After(.25f, &FRangeSmokeCheck::CheckGust);
        return;
    }
    ++AmbienceStep;
    After(AmbienceStep == 1 ? 2.45f : .75f, &FRangeSmokeCheck::CheckClassicAmbience);
}

void FRangeSmokeCheck::CheckGust()
{
    TInlineComponentArray<UAudioComponent*> Voices(Range.GetArena());
    int32 Gusts = 0;
    for (const auto* Voice : Voices)
        if (Voice->IsPlaying() && Voice->Sound && Voice->Sound->GetName().StartsWith(TEXT("CanyonGust"))) ++Gusts;
    if (Gusts == 0 && Range.GetWorld()->GetTimeSeconds() < GustDeadline)
    {
        After(.25f, &FRangeSmokeCheck::CheckGust);
        return;
    }
    Check(Gusts > 0 && Gusts <= 3, TEXT("a placed whirlwind plays a spatial wind take"));
    const auto Device = Range.GetWorld()->GetAudioDevice();
    UE_LOG(LogTemp, Display, TEXT("Classic gust at mixer %.3f s"), Device.GetAudioDevice()->GetAudioClock() - LaserPreviewMixerStart);
    UE_LOG(LogTemp, Display, TEXT("Classic ambience %s | active gusts %d"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), Gusts);
    After(3.6f, &FRangeSmokeCheck::SaveAudioPreview);
}
