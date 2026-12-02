// Historical Canyon battle recipes. Source scope and reconstruction details are in docs/canyon-meta-sources.csv.
// The shared fitter applies Switchyard armor and cooling to these explicit equipment requests.

    Register("LCT-1E 6xML Poker", "Tier 2 Low Med Laser Locust", "March 2017 tier list",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(LocustStock, 180, 0,
            {&ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), false, 0, EPositionStyle::Skirmish);

    Register("JR7-F 6xML Classic", "Tier 1 Jenner JR7-F", "September 2014 competitive",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BJR7FCStock, 300, 4,
            {&ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), false, 0, EPositionStyle::Skirmish);

    Register("JR7-O Oxide 4xSRM4", "Tier 3 High Brawler Jenner Oxide", "March 2017 tier list",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BJR7OStock, 270, 0,
            {&ISSRM4, &ISSRM4, &ISSRM4, &ISSRM4}, {{EAmmo::SRM, 4}}, 0), false, 0, EPositionStyle::CloseSupport);

    Register("RVN-4X 2xLPL", "Tier 4 High Large Pulse Raven", "March 2017 tier list",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BRVN4XStock, 265, 0,
            {&LargePulseIS, &LargePulseIS}, {}, 0), true, 0, EPositionStyle::Skirmish);

    Register("JR7-IIC-A 6xcSPL", "Tier 3 High Small Pulse Jenner IIC JR7-IIC-A", "March 2017 tier list",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BJR7IICAStock, 295, 2,
            {&ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse}, {}, 0), false, 0, EPositionStyle::CloseSupport);

    Register("BJ-3 2xPPC Jump Poptart", "Tier 3 Low PPC Blackjack BJ-3", "March 2017 tier list",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BBJ3Stock, 235, 2,
            {&PPC, &PPC}, {}, 0), true, 0);

    Register("HBK-IIC-A 2xcERPPC", "Tier 1 Low ER PPC Hunchback IIC HBK-IIC-A", "March 2017 tier list",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BHBKIICAStock, 250, 2,
            {&ERPPC, &ERPPC}, {}, 0, 22), true, 0);

    Register("HBK-4P 8xML Partyback", "Tier 2 Hunchback HBK-4P (short range)", "September 2014 competitive",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BHBK4PStock, 260, 0,
            {&ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), true, 0);

    Register("CTF-3D Gauss + 2xERPPC", "Poptart", "2016 guide",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BCTF3DStock, 280, 2,
            {&ISGaussRifle, &ISERPPC, &ISERPPC}, {{EAmmo::Gauss, 3}}, -1, -1, {2, 3, 5}), true, -1);

    Register("TDR-9SE 3xLPL Jump", "Large Pulse Lasers", "2016 guide",
        ETacticalRole::HeavyLaserVomit, Detail::MakeMetaBuild(BTDR9SEStock, 300, 2,
            {&LargePulseIS, &LargePulseIS, &LargePulseIS}, {}, 0), true, 0);

    {
        FLoadout Fit(TimberWolfProfile);
        Fit.StripEquipment();
        Detail::ClearExplicitAmmo(Fit);
        Fit.SetPreset(ERegion::LeftArm, EPreset::EE);
        Fit.SetPreset(ERegion::RightArm, EPreset::EE);
        Fit.SetPreset(ERegion::LeftTorso, EPreset::EEE);
        Fit.SetPreset(ERegion::RightTorso, EPreset::EEE);
        Fit.SetPreset(ERegion::Hull, EPreset::E);
        if (!Fit.SetWeapon(4, LargePulseClan.Id)) Detail::RecipeError(Fit, LargePulseClan.Id);
        if (!Fit.SetWeapon(6, LargePulseClan.Id)) Detail::RecipeError(Fit, LargePulseClan.Id);
        if (!Fit.SetWeapon(7, ERMediumLaser.Id)) Detail::RecipeError(Fit, ERMediumLaser.Id);
        if (!Fit.SetWeapon(9, ERMediumLaser.Id)) Detail::RecipeError(Fit, ERMediumLaser.Id);
        if (!Fit.SetWeapon(8, ERMediumLaser.Id)) Detail::RecipeError(Fit, ERMediumLaser.Id);
        if (!Fit.SetWeapon(11, ERMediumLaser.Id)) Detail::RecipeError(Fit, ERMediumLaser.Id);
        Detail::SetJumpJetsSmart(Fit, 2);
        if (Fit.JumpJetCount() != 2) Detail::RecipeError(Fit, "jump jets");
        Detail::Optimize2017CompArmorAndSinks(Fit);
        // Preserve the duel-tested cooling layout when fitting the shoulder banks.
        FRegionSlots Sinks{};
        Sinks[MechChassis::ToIndex(ERegion::LeftArm)] = 3;
        Sinks[MechChassis::ToIndex(ERegion::RightArm)] = 2;
        Sinks[MechChassis::ToIndex(ERegion::LeftTorso)] = 3;
        Sinks[MechChassis::ToIndex(ERegion::RightTorso)] = 3;
        if (!Fit.SetSinkLayout(Sinks, 5)) Detail::RecipeError(Fit, "heat sinks");
        // Clan XL occupies two slots per torso. Repack the same cooling if a side is full.
        if (!Fit.CriticalFit().bFits) Detail::Optimize2017CompArmorAndSinks(Fit, 0, Fit.GetSinkCount());
        Register("TBR 2xcLPL 4xcERML", "TBR-Prime", "2016 guide", ETacticalRole::HeavyLaserVomit, Fit, true);
        // Keep the tested trigger mapping after moving the mediums behind the pulse mounts.
        auto& Groups = Roster.back().Groups;
        for (int Mount : {7, 9, 8, 11}) Groups.Members[Mount] = 1;
        for (int Mount : {4, 6}) Groups.Members[Mount] = 2;
    }

    {
        FLoadout Fit(TimberWolfProfile);
        Fit.StripEquipment();
        Detail::ClearExplicitAmmo(Fit);
        Fit.SetPreset(ERegion::LeftArm, EPreset::E);
        Fit.SetPreset(ERegion::RightArm, EPreset::B);
        Fit.SetPreset(ERegion::LeftTorso, EPreset::E);
        Fit.SetPreset(ERegion::RightTorso, EPreset::E);
        Fit.SetPreset(ERegion::Hull, EPreset::E);
        if (!Fit.SetWeapon(1, GaussRifle.Id)) Detail::RecipeError(Fit, GaussRifle.Id);
        if (!Fit.SetWeapon(4, ERPPC.Id)) Detail::RecipeError(Fit, ERPPC.Id);
        if (!Fit.SetWeapon(6, ERPPC.Id)) Detail::RecipeError(Fit, ERPPC.Id);
        if (Detail::AddAmmoTons(Fit, EAmmo::ClanGauss, 3) != 3) Detail::RecipeError(Fit, "Gauss ammunition");
        Detail::SetJumpJetsSmart(Fit, 2);
        if (Fit.JumpJetCount() != 2) Detail::RecipeError(Fit, "jump jets");
        Detail::Optimize2017CompArmorAndSinks(Fit);
        Register("TBR Gauss + 2xcERPPC", "TBR-Prime", "2016 guide", ETacticalRole::HeavyGaussVomit, Fit, true);
    }

    Register("JM6-DD 3xUAC5", "Tier 2 Low UAC/5 Jagermech", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BJM6DDStock, 255, 0,
            {&ISUltraAC5, &ISUltraAC5, &ISUltraAC5}, {{EAmmo::UltraAC5, 5}}, 0), true, 0);

    Register("VTR-DS 2xPPC + Gauss", "Poptart", "2016 guide",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(DragonSlayerStock, 330, 3,
            {&ISGaussRifle, &PPC, &PPC}, {{EAmmo::Gauss, 3}}, -1), false, -1);

    Register("WHK-Prime 4xcERPPC", "Tier 2 Low ER PPCs Warhawk", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BWHKPRIMEStock, 340, 0,
            {&ERPPC, &ERPPC, &ERPPC, &ERPPC}, {}, 0), false, 0, EPositionStyle::Overwatch);

    Register("STK-3F 4xPPC", "PPC", "2015 guide",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(StalkerStock, 300, 0,
            {&PPC, &PPC, &PPC, &PPC}, {}, 0), true, 0);

    Register("AWS-8Q 3xPPC", "Tier 3 High PPC Awesome", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BAWS8QStock, 300, 0,
            {&PPC, &PPC, &PPC}, {}, 0), false, 0);

    Register("KDK-3 2xcGauss + 2xcERPPC", "MG-less Version", "2016 guide",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BKDK3Stock, 350, 0,
            {&GaussRifle, &GaussRifle, &ERPPC, &ERPPC}, {{EAmmo::ClanGauss, 5}}, 0, 17), true, 0, EPositionStyle::Overwatch);

    Register("ACH-Prime 6xcSPL", "ACH-Prime/A/B/C", "2015 guide",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BACHPRIMECStock, 240, 6,
            {&ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse}, {}, 0), false, 0, EPositionStyle::CloseSupport);

    Register("ACH-C 5xcERML", "ACH-Prime/A/B/C", "2015 guide",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BACHCStock, 240, 6,
            {&ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {}, 0), false, 0, EPositionStyle::Skirmish);

    Register("RVN-3L 2xERLL Sniper", "“ERaven”", "2016 guide",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BRVN3LCStock, 295, 0,
            {&ISERLargeLaser, &ISERLargeLaser}, {}, 0), false, 0, EPositionStyle::Overwatch);

    Register("RVN-4X 2xERLL Jump", "Laser Sniper", "2016 guide",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BRVN4XStock, 245, 4,
            {&ISERLargeLaser, &ISERLargeLaser}, {}, 0), true, 0, EPositionStyle::Overwatch);

    Register("FS9-S 5xMPL", "MPL Spam", "2016 guide",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BFS9SCStock, 280, 2,
            {&ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser}, {}, 0), false, 0, EPositionStyle::CloseSupport);

    Register("CN9-A AC10 Zombie", "AC/10 Version", "2016 guide",
        ETacticalRole::MediumBrawler, Detail::MakeMetaBuild(CenturionStock, 250, 0,
            {&AutoCannon10, &ISMediumLaser, &ISMediumLaser, &ISSRM4, &ISSRM4}, {{EAmmo::AC10, 3}, {EAmmo::SRM, 2}}, -1), false, -1);

    Register("SCR-Prime 3xcLPL", "Triple LPL Version", "2015 guide",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BSCRPRIMEStock, 330, 0,
            {&LargePulseClan, &LargePulseClan, &LargePulseClan}, {}, 0), false, 0);

    Register("NVA-Prime 12xcSPL", "Tier 2 Low Small Pulse Nova", "March 2017 tier list",
        ETacticalRole::MediumBrawler, Detail::MakeMetaBuild(BNVAPRIMEStock, 250, 5,
            {&ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse, &ClanSmallPulse}, {}, 0), false, 0);

    Register("SHC-Prime 2xcERPPC", "SHC-Prime/A/B/P", "2015 guide",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BSHCPRIMEStock, 270, 6,
            {&ERPPC, &ERPPC}, {}, 0), true, 0);

    Register("HBK-IIC-A 2xcLPL 4xcERML", "Laser Vomit", "2016 guide",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BHBKIICAStock, 255, 2,
            {&LargePulseClan, &LargePulseClan, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {}, 0), true, 0);

    Register("CPLT-C1 LRM Support", "Grimm support Catapult", "May 2013 team build",
        ETacticalRole::HeavyJumpSupport, Detail::MakeMetaBuild(CatapultStock, 300, 0,
            {&LRM15Artemis, &LRM15Artemis, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &TAG}, {{EAmmo::LRMArtemis, 6}}, 0), false, 0);

    Register("EBJ-A Gauss + 6xcERML", "EBJ-Prime/A/B/C", "2015 guide",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BEBJAStock, 325, 0,
            {&GaussRifle, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {{EAmmo::ClanGauss, 3}}, 0), true, 0);

    Register("GHR-5P 5xLL", "Tier 2 High Large Laser Grasshopper GHR-5P", "March 2017 tier list",
        ETacticalRole::HeavyLaserVomit, Detail::MakeMetaBuild(BGHR5PStock, 305, 2,
            {&ISLargeLaser, &ISLargeLaser, &ISLargeLaser, &ISLargeLaser, &ISLargeLaser}, {}, 0), true, 0);

    Register("CPLT-K2 2xGauss", "Tier 3 Catapult CPLT-K2", "September 2014 competitive",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BCPLTK2Stock, 255, 0,
            {&ISGaussRifle, &ISGaussRifle}, {{EAmmo::Gauss, 4}}, 0), true, 0);

    Register("WHM-6D 3xLPL 3xML", "Tier 2 High Laser Vomit Warhammer WHM-6D", "March 2017 tier list",
        ETacticalRole::HeavyLaserVomit, Detail::MakeMetaBuild(BWHM6DStock, 300, 0,
            {&LargePulseIS, &LargePulseIS, &LargePulseIS, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), false, 0);

    Register("LCT-1E 6xSPL Knife", "Small Pulse", "2015 catalog",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(LocustStock, 190, 0,
            {&ISSmallPulse, &ISSmallPulse, &ISSmallPulse, &ISSmallPulse, &ISSmallPulse, &ISSmallPulse}, {}, 0), false, 0);

    Register("WLF-2 5xMPL Escort", "Med Pulse", "2015 catalog",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BWLF2Stock, 280, 0,
            {&ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser}, {}, 0), false, 0);

    Register("JR7-IIC-A 6xcERML", "cERML Spam", "2016 guide",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BJR7IICAStock, 285, 2,
            {&ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {}, 0), false, 0);

    Register("HBK-4G AC20 Classic", "AC/20", "2016 guide",
        ETacticalRole::MediumBrawler, Detail::MakeMetaBuild(BHBK4GStock, 250, 0,
            {&AutoCannon20, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::AC20, 4}}, 0), true, 0);

    Register("CDA-3M UAC5 + 3xML", "Dakka", "2015 catalog",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BCDA3MStock, 300, 0,
            {&ISUltraAC5, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::UltraAC5, 3}}, 0), false, 0);

    Register("TBT-5N LRM Support", "LRMs", "2015 catalog",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(TrebuchetStock, 250, 0,
            {&ISLRM15, &ISLRM15, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::LRM, 4}}, 0), false, 0);

    Register("AS7-S AC20 4xSRM6A 2xML", "Brawler", "2016 guide",
        ETacticalRole::AssaultBrawler, Detail::MakeMetaBuild(BAS7SStock, 350, 0,
            {&AutoCannon20, &SRM6Artemis, &SRM6Artemis, &SRM6Artemis, &SRM6Artemis, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::AC20, 4}, {EAmmo::SRMArtemis, 5}}, -1), false, -1);

    Register("HGN-733C 2xUAC5 + 2xPPC", "UAC & PPCs", "2015 guide",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(BHGN733CCStock, 325, 1,
            {&ISUltraAC5, &ISUltraAC5, &PPC, &PPC}, {{EAmmo::UltraAC5, 5}}, -1), true, -1);

    Register("HGN-732B Gauss + 3xPPC", "King Pop", "2015 guide",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(BHGN732BStock, 300, 3,
            {&ISGaussRifle, &PPC, &PPC, &PPC}, {{EAmmo::Gauss, 2}}, -1), true, -1);

    Register("BLR-1G 5xERLL Ridge", "BLR-1G ER large lasers", "2017 competitive",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BBLR1GStock, 350, 0,
            {&ISERLargeLaser, &ISERLargeLaser, &ISERLargeLaser, &ISERLargeLaser, &ISERLargeLaser}, {}, 0), true, 0);

    Register("DWF-S 2xcGauss + 2xcERPPC", "DWF-S", "2016 guide",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(BDWFSStock, 300, 3,
            {&GaussRifle, &GaussRifle, &ERPPC, &ERPPC}, {{EAmmo::ClanGauss, 5}}, 0), true, 0);

    Register("HBR-F 2xcLPL 4xcERML", "Laser Vomit", "2014 guide",
        ETacticalRole::HeavyLaserVomit, Detail::MakeMetaBuild(BHBRFCStock, 325, 0,
            {&LargePulseClan, &LargePulseClan, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {}, 0), true, 0);

    Register("MAD-3R Gauss + 2xERPPC", "Gauss Version", "2016 guide",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BMAD3RStock, 300, 0,
            {&ISGaussRifle, &ISERPPC, &ISERPPC}, {{EAmmo::Gauss, 3}}, 0), true, 0);

    // Added 2026-11-25 from the archived MetaMechs lists: each was test-fitted on the variant named in the recipe, which is the
    // stock export with enough weapon stations for it (docs/canyon-meta-sources.csv has the source entry and the reasoning).
    Register("BLR-1G 3xLPL + 3xMPL", "Tier 1 Low Large Pulse Battlemaster BLR-2C", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BBLR1GStock, 350, 0,
            {&LargePulseIS, &LargePulseIS, &LargePulseIS, &ISMediumPulseLaser, &ISMediumPulseLaser, &ISMediumPulseLaser}, {}, 0), true, 0);

    Register("MAD-3R UAC5 + 2xPPC + 2xML", "Tier 2 High Dakka & PPC Marauder", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BMAD3RStock, 300, 0,
            {&ISUltraAC5, &PPC, &PPC, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::UltraAC5, 4}}, 0), true, 0);

    Register("DWF-S 2xcGauss 2xcLPL 4xcERML", "Tier 2 Low Gauss Vomit Dire Wolf DWF-W", "March 2017 tier list",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(BDWFSStock, 300, 0,
            {&GaussRifle, &GaussRifle, &LargePulseClan, &LargePulseClan, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {{EAmmo::ClanGauss, 5}}, 0), true, 0);

    Register("EBJ-A Gauss + 2xcLPL + cERML", "Tier 3 High Gauss Vomit Ebon Jaguar", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BEBJAStock, 325, 0,
            {&GaussRifle, &LargePulseClan, &LargePulseClan, &ERMediumLaser}, {{EAmmo::ClanGauss, 3}}, 0), true, 0);

    Register("CTF-3D 2xUAC5 + 2xLPL", "Tier 3 High Dakka Vomit Cataphract", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BCTF3DStock, 280, 2,
            {&ISUltraAC5, &ISUltraAC5, &LargePulseIS, &LargePulseIS}, {{EAmmo::UltraAC5, 4}}, 0), true, 0);

    Register("HGN-733C 2xPPC + AC20", "Tier 2 Highlander 733C", "September 2014 competitive",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(BHGN733CCStock, 300, 2,
            {&PPC, &PPC, &AutoCannon20}, {{EAmmo::AC20, 4}}, 0), true, 0);

    Register("JM6-DD 2xAC20 BoomJager", "Tier 2 Jagermech JM6-DD/S", "September 2014 competitive",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BJM6DDStock, 260, 0,
            {&AutoCannon20, &AutoCannon20}, {{EAmmo::AC20, 6}}, 0), true, 0);

    Register("KDK-3 2xcUAC10 + 2xcUAC5", "Tier 1 High Dakka Kodiak KDK-3", "March 2017 tier list",
        ETacticalRole::AssaultBrawler, Detail::MakeMetaBuild(BKDK3CStock, 375, 0,
            {&UltraAutoCannon10, &UltraAutoCannon10, &ClanUltraAC5, &ClanUltraAC5}, {{EAmmo::ClanUltraAC10, 5}, {EAmmo::ClanUltraAC5, 5}}, 0), true, 0);

    Register("MAD-IIC-SC 2xcGauss + 2xcERPPC", "Tier 1 High PPFLDakka Marauder IIC", "March 2017 tier list",
        ETacticalRole::AssaultJumpSniper, Detail::MakeMetaBuild(BMADIICSCStock, 340, 0,
            {&GaussRifle, &GaussRifle, &ERPPC, &ERPPC}, {{EAmmo::ClanGauss, 5}}, 0), true, 0, EPositionStyle::Overwatch);

    // Put one pulse laser in the right arm so the left torso can carry another double sink.
    Register("MAD-IIC 2xcLPL + 6xcERML", "Tier 1 High chassis Marauder IIC, laser fit", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BMADIICStock, 340, 0,
            {&LargePulseClan, &LargePulseClan, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser},
            {}, 0, 30, {6, 2, 0, 3, 4, 5, 7, 8}), true, 0);

    Register("WHM-6R 2xUAC5 + 2xPPC", "Tier 1 Low Dakka & PPC Warhammer WHM-6R", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BWHM6RStock, 300, 0,
            {&ISUltraAC5, &ISUltraAC5, &PPC, &PPC}, {{EAmmo::UltraAC5, 5}}, 0), false, 0);

    Register("WHM-BW 4xAC5", "Tier 1 Low Dakka Warhammer Black Widow", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BWHMBWStock, 285, 0,
            {&AutoCannon5, &AutoCannon5, &AutoCannon5, &AutoCannon5}, {{EAmmo::AC5, 7}}, 0), false, 0);

    Register("TBR-S Gauss + 2xcLPL + 2xcERML", "Tier 1 Low Gauss Vomit Timber Wolf TBR-S", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BTBRSStock, 375, 2,
            {&GaussRifle, &LargePulseClan, &LargePulseClan, &ERMediumLaser, &ERMediumLaser}, {{EAmmo::ClanGauss, 3}}, 0), true, 0);

    Register("SNV-C 4xcERLL + 4xcERML", "Tier 1 Low chassis Supernova, laser fit", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BSNVCStock, 325, 0,
            {&ERLargeLaser, &ERLargeLaser, &ERLargeLaser, &ERLargeLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser, &ERMediumLaser}, {}, 0), true, 0);

    Register("DWF-W 5xcUAC5", "Tier 2 High UAC/5s Dire Wolf", "March 2017 tier list",
        ETacticalRole::AssaultBrawler, Detail::MakeMetaBuild(BDWFWCStock, 300, 0,
            {&ClanUltraAC5, &ClanUltraAC5, &ClanUltraAC5, &ClanUltraAC5, &ClanUltraAC5}, {{EAmmo::ClanUltraAC5, 10}}, 0), true, 0);

    Register("HBK-IIC 2xcUAC10", "Tier 2 High UAC/10 Hunchback IIC HBK-IIC", "March 2017 tier list",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BHBKIICStock, 255, 2,
            {&UltraAutoCannon10, &UltraAutoCannon10}, {{EAmmo::ClanUltraAC10, 5}}, 0), true, 0);

    Register("MAL-MX90 5xAC5", "Tier 2 High Dakka Mauler", "March 2017 tier list",
        ETacticalRole::AssaultBrawler, Detail::MakeMetaBuild(BMALMX90CStock, 300, 0,
            {&AutoCannon5, &AutoCannon5, &AutoCannon5, &AutoCannon5, &AutoCannon5}, {{EAmmo::AC5, 8}}, 0), true, 0);

    Register("GHR-5H 3xLPL + 4xML", "Tier 2 High Laser Vomit Grasshopper GHR-5H", "March 2017 tier list",
        ETacticalRole::HeavyLaserVomit, Detail::MakeMetaBuild(BGHR5HCStock, 325, 2,
            {&LargePulseIS, &LargePulseIS, &LargePulseIS, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), true, 0);

    Register("BNC-3M 3xLPL + 4xML", "Tier 2 Low Large Pulse Banshee", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BBNC3MCStock, 380, 0,
            {&LargePulseIS, &LargePulseIS, &LargePulseIS, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), true, 0);

    Register("BL-7-KNT-L 3xLPL + 5xML", "Tier 2 Low Laser Vomit Black Knight", "March 2017 tier list",
        ETacticalRole::HeavyLaserVomit, Detail::MakeMetaBuild(BBL7KNTLStock, 340, 0,
            {&LargePulseIS, &LargePulseIS, &LargePulseIS, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), true, 0);

    Register("KGC-000B 4xUAC5 + 3xML", "Tier 2 Low Dakka King Crab", "March 2017 tier list",
        ETacticalRole::AssaultBrawler, Detail::MakeMetaBuild(BKGC000BCStock, 300, 0,
            {&ISUltraAC5, &ISUltraAC5, &ISUltraAC5, &ISUltraAC5, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::UltraAC5, 8}}, 0), false, 0);

    Register("SDR-5K LPL + 4xMG", "Tier 2 Low Large Pulse Spider", "March 2017 tier list",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BSDR5KCStock, 210, 4,
            {&LargePulseIS, &ISMachineGun, &ISMachineGun, &ISMachineGun, &ISMachineGun}, {{EAmmo::MachineGun, 1}}, 0), false, 0, EPositionStyle::Skirmish);

    Register("JR7-IIC 2xcSRM6 + cSRM4", "Tier 2 Low Splat Jenner IIC JR7-IIC", "March 2017 tier list",
        ETacticalRole::LightHarasser, Detail::MakeMetaBuild(BJR7IICStock, 300, 2,
            {&ClanSRM6, &ClanSRM6, &ClanSRM4}, {{EAmmo::SRM, 3}}, 0), false, 0, EPositionStyle::CloseSupport);

    Register("ENF-4R 2xLL + 3xML", "Tier 3 High Laser Vomit Enforcer", "March 2017 tier list",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BENF4RCStock, 260, 2,
            {&ISLargeLaser, &ISLargeLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {}, 0), false, 0);

    Register("STK-4N 6xLL", "Tier 3 High Large Laser Stalker", "March 2017 tier list",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BSTK4NStock, 300, 0,
            {&ISLargeLaser, &ISLargeLaser, &ISLargeLaser, &ISLargeLaser, &ISLargeLaser, &ISLargeLaser}, {}, 0), true, 0);

    Register("SHD-2H 2xAC5 + LPL", "Tier 2 Shadowhawk SHD-5M / SHD-2D2", "September 2014 competitive",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BSHD2HCStock, 270, 3,
            {&AutoCannon5, &AutoCannon5, &LargePulseIS}, {{EAmmo::AC5, 4}}, 0), false, 0);

    Register("CPLT-A1 4xSRM6 Splat", "Tier 2 Short Range Catapult CPLT-A1", "January 2017 competitive",
        ETacticalRole::HeavyJumpSupport, Detail::MakeMetaBuild(BCPLTA1CStock, 310, 2,
            {&ISSRM6, &ISSRM6, &ISSRM6, &ISSRM6}, {{EAmmo::SRM, 5}}, 0), true, 0, EPositionStyle::CloseSupport);

    Register("HBK-4SP 2xSRM6 + 5xML", "Tier 2 Short Range Hunchback HBK-4SP", "January 2017 competitive",
        ETacticalRole::MediumBrawler, Detail::MakeMetaBuild(BHBK4SPStock, 260, 0,
            {&ISSRM6, &ISSRM6, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::SRM, 3}}, 0), false, 0);

    Register("STK-5S 4xSRM6 + 6xML Brawl", "Tier 1 Stalker STK-3F / Tier 3 Stalker STK-5M", "September 2014 competitive",
        ETacticalRole::AssaultBrawler, Detail::MakeMetaBuild(BSTK5SStock, 300, 0,
            {&ISSRM6, &ISSRM6, &ISSRM6, &ISSRM6, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::SRM, 4}}, 0), true, 0);

    Register("CTF-IM 3xUAC5 + 3xML", "Tier 1 Cataphract CTF-3D (Cataphract family, Ilya Muromets dakka)", "September 2014 competitive",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BCTFIMStock, 280, 0,
            {&ISUltraAC5, &ISUltraAC5, &ISUltraAC5, &ISMediumLaser, &ISMediumLaser, &ISMediumLaser}, {{EAmmo::UltraAC5, 6}}, 0), true, 0);

    Register("LBK-Prime 2xcERPPC", "Tier 3 High ER PPC Linebacker", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BLBKPRIMEStock, 390, 0,
            {&ERPPC, &ERPPC}, {}, 0), false, 0, EPositionStyle::Overwatch);

    Register("NTG-Prime Gauss + 2xcERPPC", "Tier 1 High Poptart Night Gyr", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BNTGPRIMEStock, 300, 4,
            {&GaussRifle, &ERPPC, &ERPPC}, {{EAmmo::ClanGauss, 3}}, 0), true, 0, EPositionStyle::Overwatch);

    Register("SMN-C 2xcERPPC", "Tier 1 Low ER PPC Summoner", "March 2017 tier list",
        ETacticalRole::HeavyGaussVomit, Detail::MakeMetaBuild(BSMNCStock, 350, 5,
            {&ERPPC, &ERPPC}, {}, 0), false, 0, EPositionStyle::Overwatch);

    Register("HMN-Prime 2xcERPPC", "Tier 2 Low Poptart Huntsman", "March 2017 tier list",
        ETacticalRole::MediumSkirmisher, Detail::MakeMetaBuild(BHMNPRIMEStock, 250, 4,
            {&ERPPC, &ERPPC}, {}, 0), true, 0, EPositionStyle::Overwatch);

    {
        const auto Base = std::find_if(Roster.begin(), Roster.end(), [](const FCuratedBuild& B)
        { return SameId(B.Name, "TBR 2xcLPL 4xcERML"); });
        if (Base == Roster.end()) Detail::RecipeError(TimberWolfStock, "missing shoulder fit");
        auto Fit = Base->Loadout;
        Fit.StripEquipment();
        Detail::ClearExplicitAmmo(Fit);
        for (int Mount : {7, 8, 9, 11})
            if (!Fit.SetWeapon(Mount, ERLargeLaser.Id)) Detail::RecipeError(Fit, "ER large shoulder mount");
        Register("TBR 4xcERLL", "Canyon shoulder laser fit", "Canyon trials",
            ETacticalRole::HeavyLaserVomit, Fit, true);
    }

    Register("DWF-S 3xcGauss + 3xcERLL", "Canyon staggered Gauss fit", "Canyon trials",
        ETacticalRole::AssaultRidgePoker, Detail::MakeMetaBuild(BDWFSStock, 300, 0,
            {&GaussRifle, &GaussRifle, &GaussRifle, &ERLargeLaser, &ERLargeLaser, &ERLargeLaser},
            {{EAmmo::ClanGauss, 5}}, 0, 12, {1, 4, 8, 3, 7, 10}), true);
