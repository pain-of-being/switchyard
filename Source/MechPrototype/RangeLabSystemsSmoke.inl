// Exercises the real bay, persisted fit, Slate input and deployed armor/engine using a disposable user profile.
void FRangeControlSmoke::ScriptLabSystems(bool bReload)
{
    using Armory::EEngineType;
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeJumpJetFit")))
    {
        if (!bReload)
        {
            Tap(EKeys::L);
            const auto ClickJet = [this](const TCHAR* Tag)
            {
                Expect(Tag, [this, Tag] { return UseLabPointer(Pilot.GetMechLab(), Tag); }, 5.f);
            };
            ClickJet(TEXT("Lab.Jets.Hull.Remove"));
            ClickJet(TEXT("Lab.Jets.Hull.Remove"));
            ClickJet(TEXT("Lab.Jets.LeftLeg.Remove"));
            ClickJet(TEXT("Lab.Jets.RightLeg.Remove"));
            Expect(TEXT("zero-jet Victor fit applies"), [this]
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && !Lab->GetDraft().JumpJetCount() && Lab->ApplyDraft();
            });
            Press(EKeys::SpaceBar);
            Wait(.2f);
            Expect(TEXT("a stripped chassis cannot ignite its jets"), [this]
            { return !Pilot.HasJumpJets() && !Sys().bJets && Sys().bGrounded; });
            Lift(EKeys::SpaceBar);
            Tap(EKeys::L);
            ClickJet(TEXT("Lab.Region.RightLeg"));
            ClickJet(TEXT("Lab.Tab.Gear"));
            ClickJet(TEXT("Lab.Gear.Jet"));
            Expect(TEXT("one-jet fit applies"), [this]
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && Lab->GetDraft().JumpJetCount() == 1 && Lab->ApplyDraft();
            });
        }
        Expect(TEXT("pilot and saved bay both have one jump jet"), [this]
        { return Arms().GetLoadout().JumpJetCount() == 1 && RangeMechInventory::Load().Active().Fit.JumpJetCount() == 1; });
        Press(EKeys::SpaceBar);
        ExpectMotion(TEXT("single jet reaches takeoff speed on a short tap"), [this]
        { return Sys().bJets && !Sys().bGrounded && Sys().VerticalSpeed >= 500.f; }, .55f);
        Lift(EKeys::SpaceBar);
        Expect(TEXT("single jet cuts cleanly while still rising"), [this]
        { return !Sys().bJets && Sys().VerticalSpeed > 0.f; });
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeLabLegacyOverweight")))
    {
        // Seed a disposable Saved/Config/Windows(Editor)/GameUserSettings.ini with tests/fixtures/mech_lab_v1/GameUserSettings.ini.
        // Its original station rows install two Gauss rifles in the Victor's right arm.
        Do([this]
        {
            const auto Inventory = RangeMechInventory::Load();
            const auto& Saved = Inventory.Active().Fit;
            const auto& Flying = Arms().GetLoadout();
            UE_LOG(LogTemp, Display, TEXT("Legacy bay %d | saved %s %.4f t slot 3 '%s' CT %d/%d | deployed %s %.4f t slot 3 '%s'"),
                Inventory.ActiveId, UTF8_TO_TCHAR(Saved.Chassis().Id), Saved.TotalTons(), UTF8_TO_TCHAR(Saved.ItemIdAt(3)),
                Saved.Armor(ERegion::Hull), Saved.Armor(ERegion::Hull, true), UTF8_TO_TCHAR(Flying.Chassis().Id),
                Flying.TotalTons(), UTF8_TO_TCHAR(Flying.ItemIdAt(3)));
        });
        Expect(TEXT("an overweight V1 bay retains both Gauss rifles while the pilot flies its stock chassis"), [this]
        {
            const auto& Flying = Arms().GetLoadout();
            const auto Inventory = RangeMechInventory::Load();
            const auto& Saved = Inventory.Active().Fit;
            return Flying.IsDragonSlayer() && Flying.IsDeployable() && !Flying.WeaponAt(3) && !Saved.IsDeployable() &&
                Armory::SameId(Saved.ItemIdAt(3), Armory::ISGaussRifle.Id) && Saved.GetEngine() == Armory::DragonSlayerStock.GetEngine() &&
                Saved.Armor(ERegion::Hull) == 70 && Saved.Armor(ERegion::Hull, true) == 30;
        });
        Tap(EKeys::L);
        Expect(TEXT("opening the legacy bay shows its original overweight draft and prevents Apply"), [this]
        {
            const auto Lab = Pilot.GetMechLab();
            return Lab && !Lab->GetDraft().IsDeployable() && Armory::SameId(Lab->GetDraft().ItemIdAt(3), Armory::ISGaussRifle.Id) && !Lab->ApplyDraft();
        });
        Do([this]
        {
            if (auto Lab = Pilot.GetMechLab())
            {
                Lab->SetSocketWeapon(ERegion::RightArm, 1, nullptr);
                Lab->SetArmorFacing(ERegion::Hull, true, 17);
                Lab->ApplyDraft();
            }
        });
        Expect(TEXT("a corrected V1 design deploys from the original bay and stores the new armor field"), [this]
        {
            const auto Inventory = RangeMechInventory::Load();
            return !Pilot.GetMechLab() && Inventory.ActiveId == 2 && Inventory.Active().Fit.IsDeployable() &&
                !Inventory.Active().Fit.WeaponAt(3) && Inventory.Active().Fit.Armor(ERegion::Hull, true) == 17 &&
                Pilot.GetDamageModel().GetHealth(ERegion::Hull).RearArmor == 17.f;
        });
        return;
    }
    const auto Matches = [this]
    {
        const auto& Fit = Arms().GetLoadout();
        const auto& Model = Pilot.GetDamageModel();
        return Fit.IsDragonSlayer() && Fit.GetEngine() == Armory::FEngine{EEngineType::XLR, 160} &&
            Fit.Armor(ERegion::Hull) == 52 && Fit.Armor(ERegion::Hull, true) == 19 &&
            Fit.GetArmorMaterial() == Armory::EArmorMaterial::LightFerro && !Fit.UsesEndo() && !Fit.UsesDoubleSinks() &&
            Fit.GetSinkCount() == 15 && Fit.HasManualSinks() &&
            Fit.ExternalSinkCount(ERegion::LeftArm) >= 5 && Fit.ExternalSinkCount(ERegion::LeftTorso) >= 3 && Model.Definition().bSingleHeatSinks &&
            Model.Definition().Engine == EEngineType::XLR &&
            Model.GetHealth(ERegion::Hull).FrontArmor == 52.f && Model.GetHealth(ERegion::Hull).RearArmor == 19.f &&
            FMath::IsNearlyEqual(Pilot.GetDriveCalibration().Forward, TimberWolf::VictorForward * 160. / 330., .01);
    };
    if (bReload)
    {
        Expect(TEXT("a second process restores the bay engine, speed and both independent armor facings"), Matches);
        return;
    }
    Expect(TEXT("Victor starts on its XLR 330 and stock front and rear armor"), [this]
    {
        const auto& Fit = Arms().GetLoadout();
        return Fit.IsDragonSlayer() && Fit.GetEngine() == Armory::DragonSlayerStock.GetEngine() &&
            Fit.Armor(ERegion::Hull) == 70 && Fit.Armor(ERegion::Hull, true) == 30;
    });
    Tap(EKeys::L);
    const auto Click = [this](const TCHAR* Tag)
    {
        Expect(Tag, [this, Tag] { return UseLabPointer(Pilot.GetMechLab(), Tag); }, 5.f);
    };
    Click(TEXT("Lab.Tab.Chassis"));
    Click(TEXT("Lab.Chassis.Ferro"));
    Expect(TEXT("full Ferro uses fourteen slots and blocks the stock Victor from deploying"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        if (!Lab) return false;
        const auto& Fit = Lab->GetDraft();
        return Fit.GetArmorMaterial() == Armory::EArmorMaterial::Ferro && Fit.ArmorUpgrade().Slots == 14 &&
            !Fit.CriticalFit().bFits && !Lab->ApplyDraft();
    }, 5.f);
    Expect(TEXT("warehouse engine tab responds to a real pointer at the chosen resolution"), [this]
    {
        return UseLabPointer(Pilot.GetMechLab(), TEXT("Lab.Tab.Engines"));
    }, 5.f);
    Expect(TEXT("the single XLR series lists every IS rating, with ratings outside the Victor's range disabled"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        const auto Small = FindLabControl(Lab, TEXT("Lab.Engine.XLR.100"));
        const auto Below = FindLabControl(Lab, TEXT("Lab.Engine.XLR.155"));
        const auto Min = FindLabControl(Lab, TEXT("Lab.Engine.XLR.160"));
        const auto Max = FindLabControl(Lab, TEXT("Lab.Engine.XLR.400"));
        return Small && !Small->IsEnabled() && Below && !Below->IsEnabled() && Min && Min->IsEnabled() && Max && Max->IsEnabled() &&
            !FindLabControl(Lab, TEXT("Lab.Engine.STD.160")) && !FindLabControl(Lab, TEXT("Lab.Engine.XL.330"));
    });
    Expect(TEXT("a heavier XLR rating adds its engine mass to the blocked draft and leaves the flying engine alone"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        if (!Lab || !Lab->SetFittedEngine({EEngineType::XLR, 400})) return false;
        auto Archived = Lab->GetDraft();
        const double Added = Armory::EngineAssemblyTons({EEngineType::XLR, 400}) - Armory::EngineAssemblyTons(Armory::DragonSlayerStock.GetEngine());
        const auto Button = FindLabControl(Lab, TEXT("Lab.Apply"));
        return Archived.SetEngine(Armory::DragonSlayerStock.GetEngine()) && Added > 0. &&
            FMath::IsNearlyEqual(Lab->GetDraft().TotalTons() - Archived.TotalTons(), Added, 1.e-6) &&
            Button && !Button->IsEnabled() && !Lab->ApplyDraft() && Arms().GetLoadout().GetEngine() == Armory::DragonSlayerStock.GetEngine();
    });
    Expect(TEXT("the painted head armor slider changes its points without touching structure"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Lab && UseLabPointer(Lab, TEXT("Lab.Armor.Cockpit.Front")) && Lab->GetDraft().Armor(ERegion::Cockpit) < 18 &&
            Pilot.GetDamageModel().GetHealth(ERegion::Cockpit).Structure == 15.f;
    }, 2.f);
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            Lab->SetFittedEngine({EEngineType::XLR, 160});
            Lab->SetArmorFacing(ERegion::Hull, false, 52);
            Lab->SetArmorFacing(ERegion::Hull, true, 19);
        }
    });
    Click(TEXT("Lab.Tab.Chassis"));
    Click(TEXT("Lab.Chassis.LightFerro"));
    Click(TEXT("Lab.Chassis.StandardStructure"));
    Click(TEXT("Lab.Chassis.SingleSinks"));
    Click(TEXT("Lab.Tab.Gear"));
    Click(TEXT("Lab.Region.LeftArm"));
    // A 160 engine supplies six integral sinks and no extra bays. The one stock external sink stays put.
    for (int N = 0; N < 5; ++N) Click(TEXT("Lab.Gear.Sink"));
    Click(TEXT("Lab.Region.LeftTorso"));
    for (int N = 0; N < 3; ++N) Click(TEXT("Lab.Gear.Sink"));
    Expect(TEXT("the chassis tab applies lighter armor, standard structure and an adjusted single sink count"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Lab && Lab->GetDraft().IsDeployable() && Lab->GetDraft().GetSinkCount() == 15;
    }, 5.f);
    Do([]
    {
        FString Directory;
        if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, TEXT("LabEngineArmor.png")), true, false);
    });
    Wait(.3f);
    Expect(TEXT("the underweight design can deploy from the painted Apply button"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Lab && Lab->GetDraft().IsDeployable() && UseLabPointer(Lab, TEXT("Lab.Apply"));
    }, 2.f);
    Expect(TEXT("deployment applies the fitted engine top speed and actual facing maxima"), Matches);
    Expect(TEXT("the active inventory record stores the same engine and plates independently of the runtime copy"), []
    {
        const auto Inventory = RangeMechInventory::Load();
        const auto& Fit = Inventory.Active().Fit;
        return Fit.GetEngine() == Armory::FEngine{EEngineType::XLR, 160} &&
            Fit.Armor(ERegion::Hull) == 52 && Fit.Armor(ERegion::Hull, true) == 19 &&
            Fit.GetArmorMaterial() == Armory::EArmorMaterial::LightFerro && !Fit.UsesEndo() && !Fit.UsesDoubleSinks() && Fit.GetSinkCount() == 15;
    });
    Expect(TEXT("the duel fit payload carries armor material, structure and cooling"), [this]
    {
        const auto& Fit = Arms().GetLoadout();
        auto Remote = Armory::DragonSlayerStock;
        TimberWolf::FGroupSetup Groups;
        const auto Packed = RangeDuelFit::Pack(Fit, Arms().Groups);
        return Packed.Num() && Packed[0] == 15 && RangeDuelFit::Unpack(Packed, Remote, Groups) &&
            Remote.CriticalFit().ExternalSinks == Fit.CriticalFit().ExternalSinks &&
            !Armory::SectionDiffers(Fit, Remote, ERegion::Hull);
    });
}
