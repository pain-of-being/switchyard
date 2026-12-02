// October roster additions. Firing data comes from client 1.4.343.0.
    inline constexpr auto NarcBeacon =
        Launcher("NarcBeacon", "NARC", 0.1, 0, 7.0, Rack(1, 1, 0.25, 500).Spreads(0, 0))
            .From2017<1029>().Shoves(0.0).Feeds("NARCAmmo", 1).Looks(ISSRM6.Look);

    inline constexpr auto TAG =
        Laser("TAG", "TAG", 0., 0., 0., .1)
            .From2017<1037>().Shoves(0.0).Looks(ERSmallLaser.Look);

    inline constexpr auto SRM4Artemis =
        Launcher("SRM4Artemis", "SRM4 + ART", 2.15, 2.7, 3.0, Rack(4, 4, 0, 500).Spreads(3.75, 3.75))
            .From2017<1039>().Shoves(0.11).Feeds("SRMAmmoArtemis", 4).Looks(ISSRM6.Look).WithArtemis();

    inline constexpr auto SRM6Artemis =
        Launcher("SRM6Artemis", "SRM6 + ART", 2.15, 3.4, 3.75, Rack(6, 6, 0, 500).Spreads(4.25, 4.25))
            .From2017<1040>().Shoves(0.11).Feeds("SRMAmmoArtemis", 6).Looks(ISSRM6.Look).WithArtemis();

    inline constexpr auto LRM5Artemis =
        Launcher("LRM5Artemis", "LRM5 + ART", 1.0, 2.2, 3.25, Rack(5, 5, 0.0, 210).Guided(2.0).Spreads(4.7, 3.7))
            .From2017<1041>().Shoves(0.15).Feeds("LRMAmmoArtemis", 5).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto LRM10Artemis =
        Launcher("LRM10Artemis", "LRM10 + ART", 1.0, 3.6, 3.7, Rack(10, 10, 0.0, 210).Guided(2.0).Spreads(4.7, 3.7))
            .From2017<1042>().Shoves(0.15).Feeds("LRMAmmoArtemis", 10).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto LRM15Artemis =
        Launcher("LRM15Artemis", "LRM15 + ART", 1.0, 4.5, 4.0, Rack(15, 15, 0.0, 210).Guided(2.0).Spreads(5.7, 4.7))
            .From2017<1043>().Shoves(0.15).Feeds("LRMAmmoArtemis", 15).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto LRM20Artemis =
        Launcher("LRM20Artemis", "LRM20 + ART", 1.0, 5.4, 4.3, Rack(20, 20, 0.0, 210).Guided(2.0).Spreads(5.7, 4.7))
            .From2017<1044>().Shoves(0.15).Feeds("LRMAmmoArtemis", 20).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto LBXAutoCannon2 =
        Cannon("LBXAutoCannon2", "LB 2-X", EMount::Ballistic, 1, 0.25, 0.65, Shell(2000).Falls().Scatters(2, 0.25))
            .From2017<1050>().Shoves(0.04).Feeds("LB2-XACAmmo", 1).Looks(ISLB10X.Look);

    inline constexpr auto RotaryAutoCannon2 =
        Cannon("RotaryAutoCannon2", "RAC/2", EMount::Ballistic, 0.66, 2.0 / 10., 1. / 10., Shell(1500).Falls().Rotary(0.75, 2.0, 8.0, 10.0, 0.037, 10))
            .From2017<1058>().Shoves(0.02).Feeds("RotaryAC2Ammo", 1).Looks(AutoCannon5.Look);

    inline constexpr auto RotaryAutoCannon5 =
        Cannon("RotaryAutoCannon5", "RAC/5", EMount::Ballistic, 1.1, 3.25 / 10., 1. / 10., Shell(1300).Falls().Rotary(0.75, 2.0, 8.0, 10.0, 0.037, 10))
            .From2017<1059>().Shoves(0.02).Feeds("RotaryAC5Ammo", 1).Looks(AutoCannon5.Look);

    inline constexpr auto HeavyMachineGun =
        Repeater("HeavyMachineGun", "HEAVY MG", EMount::Ballistic, 0.15, 0.0, 10.0, 1.0)
            .From2017<1061>().Shoves(0.002).Feeds("HeavyMachineGunAmmo", 1).Looks(MachineGun.Look);

    inline constexpr auto MRM40 =
        Launcher("MRM40", "MRM40", 1.0, 10, 4.5, Rack(40, 1, 0.0128, 800).Spreads(4.6, 4.6))
            .From2017<1067>().Shoves(0.11).Feeds("MRMAmmo", 40).Looks(ISSRM6.Look);

    inline constexpr auto ClanLBXAutoCannon2 =
        Cannon("ClanLBXAutoCannon2", "C-LB 2-X", EMount::Ballistic, 1, 0.25, 0.65, Shell(2000).Falls().Scatters(2, 0.25))
            .From2017<1200>().Shoves(0.04).Feeds("ClanLB2-XACAmmo", 1).Looks(ISLB10X.Look);

    inline constexpr auto ClanLBXAutoCannon5 =
        Cannon("ClanLBXAutoCannon5", "C-LB 5-X", EMount::Ballistic, 1, 0.7, 1.25, Shell(1700).Falls().Scatters(5, 0.4))
            .From2017<1201>().Shoves(0.04).Feeds("ClanLB5-XACAmmo", 1).Looks(ISLB10X.Look);

    inline constexpr auto ClanLBXAutoCannon10 =
        Cannon("LBXAutoCannon10", "C-LB 10-X", EMount::Ballistic, 1, 1.5, 2, Shell(1500).Falls().Scatters(10, 0.9))
            .From2017<1202>().Shoves(0.04).Feeds("ClanLB10-XACAmmo", 1).Looks(ISLB10X.Look);

    inline constexpr auto ClanLBXAutoCannon20 =
        Cannon("ClanLBXAutoCannon20", "C-LB 20-X", EMount::Ballistic, 1, 4.0, 3.5, Shell(1100).Falls().Scatters(20, 1.0))
            .From2017<1203>().Shoves(0.04).Feeds("ClanLB20-XACAmmo", 1).Looks(ISLB10X.Look);

    inline constexpr auto ClanLRM5Artemis =
        Launcher("ClanLRM5Artemis", "C-LRM5 + ART", 1.0, 2.1, 3.5, Rack(5, 2, 0.05, 210).Guided(2.0).Spreads(5.05, 4.05))
            .From2017<1222>().Shoves(0.08).Feeds("ClanLRMAmmoArtemis", 5).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto ClanLRM10Artemis =
        Launcher("ClanLRM10Artemis", "C-LRM10 + ART", 1.0, 4.0, 4.0, Rack(10, 2, 0.05, 210).Guided(2.0).Spreads(5.05, 4.05))
            .From2017<1223>().Shoves(0.08).Feeds("ClanLRMAmmoArtemis", 10).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto ClanLRM15Artemis =
        Launcher("ClanLRM15Artemis", "C-LRM15 + ART", 1.0, 5.0, 4.3, Rack(15, 2, 0.05, 210).Guided(2.0).Spreads(6.05, 5.05))
            .From2017<1224>().Shoves(0.08).Feeds("ClanLRMAmmoArtemis", 15).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto ClanLRM20Artemis =
        Launcher("ClanLRM20Artemis", "C-LRM20 + ART", 1.0, 6.0, 4.6, Rack(20, 2, 0.05, 210).Guided(2.0).Spreads(6.05, 5.05))
            .From2017<1225>().Shoves(0.08).Feeds("ClanLRMAmmoArtemis", 20).Looks(LRM20.Look).WithArtemis();

    inline constexpr auto ClanSRM4Artemis =
        Launcher("ClanSRM4Artemis", "C-SRM4 + ART", 2.0, 2.7, 3.0, Rack(4, 4, 0, 500).Spreads(4.25, 4.25))
            .From2017<1230>().Shoves(0.11).Feeds("ClanSRMAmmoArtemis", 4).Looks(ISSRM6.Look).WithArtemis();

    inline constexpr auto ClanSRM6Artemis =
        Launcher("ClanSRM6Artemis", "C-SRM6 + ART", 2.0, 3.4, 3.75, Rack(6, 6, 0, 500).Spreads(4.5, 4.5))
            .From2017<1231>().Shoves(0.11).Feeds("ClanSRMAmmoArtemis", 6).Looks(ISSRM6.Look).WithArtemis();

    inline constexpr auto ClanNarcBeacon =
        Launcher("ClanNarcBeacon", "C-NARC", 0.1, 0, 7.0, Rack(1, 1, 0.25, 500).Spreads(0, 0))
            .From2017<1235>().Shoves(0.0).Feeds("ClanNARCAmmo", 1).Looks(ISSRM6.Look);

    inline constexpr auto ClanTAG =
        Laser("ClanTAG", "C-TAG", 0., 0., 0., .1)
            .From2017<1236>().Shoves(0.0).Looks(ERSmallLaser.Look);

    inline constexpr auto ClanLightMachineGun =
        Repeater("ClanLightMachineGun", "C-LIGHT MG", EMount::Ballistic, 0.085, 0.0, 10.0, 0.23)
            .From2017<1242>().Shoves(0.001).Feeds("ClanLightMachineGunAmmo", 1).Looks(MachineGun.Look);

    inline constexpr auto ClanHeavyMachineGun =
        Repeater("ClanHeavyMachineGun", "C-HEAVY MG", EMount::Ballistic, 0.14, 0.0, 10.0, 1.3)
            .From2017<1243>().Shoves(0.001).Feeds("ClanHeavyMachineGunAmmo", 1).Looks(MachineGun.Look);

    inline constexpr auto ClanATM6 =
        Launcher("ClanATM6", "C-ATM6", 2.0, 4.1, 4, Rack(6, 1, 0.05, 242).Guided(2.0).Spreads(5.39, 4.12))
            .From2017<1250>().Shoves(0.15).Feeds("ClanATMAmmo", 6).Looks(LRM20.Look);

    inline constexpr auto ClanATM9 =
        Launcher("ClanATM9", "C-ATM9", 2.0, 5.8, 5, Rack(9, 1, 0.05, 242).Guided(2.0).Spreads(6.05, 4.8))
            .From2017<1251>().Shoves(0.15).Feeds("ClanATMAmmo", 9).Looks(LRM20.Look);

    inline constexpr auto ClanATM12 =
        Launcher("ClanATM12", "C-ATM12", 2.0, 7.5, 5.0, Rack(12, 1, 0.05, 242).Guided(2.0).Spreads(6.05, 4.8))
            .From2017<1252>().Shoves(0.15).Feeds("ClanATMAmmo", 12).Looks(LRM20.Look);
