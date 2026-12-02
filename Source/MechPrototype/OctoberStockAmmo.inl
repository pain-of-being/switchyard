struct FOctoberBin
{
    EAmmo Kind;
    const char* Consumer;
    bool Clan;
    double Tons;
    int Rounds;
    int Pool;
};
inline constexpr std::array<FOctoberBin, 36> OctoberBins = {{
    {EAmmo::NARC, "NARCAmmo", false, 1.0, 16, 0},
    {EAmmo::NARCHalf, "NARCAmmo", false, 0.5, 8, 0},
    {EAmmo::SRMArtemis, "SRMAmmoArtemis", false, 1.0, 150, 1},
    {EAmmo::SRMArtemisHalf, "SRMAmmoArtemis", false, 0.5, 75, 1},
    {EAmmo::LRMArtemis, "LRMAmmoArtemis", false, 1.0, 240, 2},
    {EAmmo::LRMArtemisHalf, "LRMAmmoArtemis", false, 0.5, 120, 2},
    {EAmmo::LB2X, "LB2-XACAmmo", false, 1.0, 120, 3},
    {EAmmo::LB2XHalf, "LB2-XACAmmo", false, 0.5, 60, 3},
    {EAmmo::RotaryAC2, "RotaryAC2Ammo", false, 1.0, 480, 4},
    {EAmmo::RotaryAC2Half, "RotaryAC2Ammo", false, 0.5, 240, 4},
    {EAmmo::RotaryAC5, "RotaryAC5Ammo", false, 1.0, 240, 5},
    {EAmmo::RotaryAC5Half, "RotaryAC5Ammo", false, 0.5, 120, 5},
    {EAmmo::HeavyMachineGun, "HeavyMachineGunAmmo", false, 1.0, 1800, 6},
    {EAmmo::HeavyMachineGunHalf, "HeavyMachineGunAmmo", false, 0.5, 900, 6},
    {EAmmo::MRM, "MRMAmmo", false, 1.0, 340, 7},
    {EAmmo::MRMHalf, "MRMAmmo", false, 0.5, 170, 7},
    {EAmmo::ClanLB2X, "ClanLB2-XACAmmo", true, 1.0, 120, 8},
    {EAmmo::ClanLB2XHalf, "ClanLB2-XACAmmo", true, 0.5, 60, 8},
    {EAmmo::ClanLB5X, "ClanLB5-XACAmmo", true, 1.0, 48, 9},
    {EAmmo::ClanLB5XHalf, "ClanLB5-XACAmmo", true, 0.5, 24, 9},
    {EAmmo::ClanLB10X, "ClanLB10-XACAmmo", true, 1.0, 23, 10},
    {EAmmo::ClanLB10XHalf, "ClanLB10-XACAmmo", true, 0.5, 11, 10},
    {EAmmo::ClanLB20X, "ClanLB20-XACAmmo", true, 1.0, 10, 11},
    {EAmmo::ClanLB20XHalf, "ClanLB20-XACAmmo", true, 0.5, 5, 11},
    {EAmmo::ClanLRMArtemis, "ClanLRMAmmoArtemis", true, 1.0, 240, 12},
    {EAmmo::ClanLRMArtemisHalf, "ClanLRMAmmoArtemis", true, 0.5, 120, 12},
    {EAmmo::ClanSRMArtemis, "ClanSRMAmmoArtemis", true, 1.0, 120, 13},
    {EAmmo::ClanSRMArtemisHalf, "ClanSRMAmmoArtemis", true, 0.5, 60, 13},
    {EAmmo::ClanNARC, "ClanNARCAmmo", true, 1.0, 13, 14},
    {EAmmo::ClanNARCHalf, "ClanNARCAmmo", true, 0.5, 6, 14},
    {EAmmo::ClanLightMachineGun, "ClanLightMachineGunAmmo", true, 1.0, 3200, 15},
    {EAmmo::ClanLightMachineGunHalf, "ClanLightMachineGunAmmo", true, 0.5, 1600, 15},
    {EAmmo::ClanHeavyMachineGun, "ClanHeavyMachineGunAmmo", true, 1.0, 1600, 16},
    {EAmmo::ClanHeavyMachineGunHalf, "ClanHeavyMachineGunAmmo", true, 0.5, 800, 16},
    {EAmmo::ClanATM, "ClanATMAmmo", true, 1.0, 105, 17},
    {EAmmo::ClanATMHalf, "ClanATMAmmo", true, 0.5, 52, 17},
}};
inline constexpr int OctoberPoolCount = 18;
constexpr const FOctoberBin* OctoberBin(EAmmo Kind)
{
    const int I = int(Kind) - int(OctoberBins.front().Kind);
    return I >= 0 && I < int(OctoberBins.size()) ? &OctoberBins[I] : nullptr;
}
constexpr int OctoberPool(const char* Ammo)
{
    if (!*Ammo) return -1;
    for (const auto& Bin : OctoberBins) if (SameId(Bin.Consumer, Ammo)) return Bin.Pool;
    return -1;
}
