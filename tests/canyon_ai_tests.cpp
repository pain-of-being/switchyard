// Focused portable C++17 tests for Switchyard's October 2017 Canyon Network AI system:
//   1. Curated 2017 chassis whitelist, non-2017 exclusion (Piranha/Sunder/BullShark/LGD),
//      all curated builds deployable, front-loaded armor, DHS, and MechLab mutator.
//   2. Canyon ridge occlusion, allied sightline cues and line-of-sight requirements for a missile lock.
//   3. 2v2 teammate interaction: allied focus-fire, R-spot assist, and friendly-fire occlusion.
//   4. Trained neural pilot (CanyonTrainedWeights.h) stability & 2v2 combat performance.
//   5. Route planning on the walkability grid: walkable routes between Canyon spawns, and lances that meet.

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "CanyonTrainedWeights.h"
#include "../tools/mech-ai/CanyonFitTrials.h"

using namespace CanyonAI2017;

namespace
{
int Failures = 0;

void Check(bool Condition, const char* What)
{
    if (!Condition)
    {
        ++Failures;
        std::printf("FAIL: %s\n", What);
    }
}

int FindBuildIndex(const std::vector<FCuratedBuild>& Roster, const char* Name)
{
    for (std::size_t I = 0; I < Roster.size(); ++I)
        if (std::strcmp(Roster[I].Name, Name) == 0) return static_cast<int>(I);
    return -1;
}

void TestCurated2017RosterAndExclusions()
{
    // Verify authentic 2013-2017 whitelist vs post-2017 / custom / meme / escort exclusions
    Check(IsWhitelisted2017Chassis(Armory::TimberWolfProfile), "Timber Wolf is whitelisted for Canyon AI");
    Check(IsWhitelisted2017Chassis(Armory::VictorProfile), "Victor Dragon Slayer is whitelisted for Canyon AI");
    Check(IsWhitelisted2017Chassis(Armory::StalkerProfile), "Stalker STK-3F is whitelisted for Canyon AI");
    Check(IsWhitelisted2017Chassis(Armory::CatapultProfile), "Catapult CPLT-C1 is whitelisted for Canyon AI");
    Check(IsWhitelisted2017Chassis(Armory::CenturionProfile), "Centurion CN9-A is whitelisted for Canyon AI");
    Check(IsWhitelisted2017Chassis(Armory::TrebuchetProfile), "Trebuchet TBT-5N is whitelisted for Canyon AI");
    Check(IsWhitelisted2017Chassis(Armory::LocustProfile), "Locust LCT-1E is whitelisted for Canyon AI");

    Check(!IsWhitelisted2017Chassis(Armory::PiranhaProfile), "Post-2017 Piranha (Jan 2018) is excluded");
    Check(!IsWhitelisted2017Chassis(Armory::SunderProfile), "Non-2017 Sunder is excluded");
    Check(!IsWhitelisted2017Chassis(Armory::BAS7DDCESCORTStock.Chassis()), "Training-only escort Atlas is excluded");
    Check(IsExcludedNon2017OrFiller("BSK-1"), "Bull Shark is excluded");
    Check(IsExcludedNon2017OrFiller("BANHSCLGD"), "Modern Legend skin variant is excluded");
    Check(IsExcludedNon2017OrFiller("CGR-1A1"), "Meme Charger 1A1 is excluded");
    Check(IsExcludedNon2017OrFiller("CHP-2N"), "Post-2017 Champion is excluded");

    const auto& Roster = GetCurated2017Roster();
    std::array<int, 4> ClassCounts{};
    int FactionsSeen = 0, PreClanCount = 0, PreviousRecipeId = -1;
    for (const auto& Entry : Roster)
    {
        Check(CanDamageAtCanyonRange(Entry.Loadout), "every Canyon parent can deal damage at 400 m");
        Check(Entry.RecipeId > PreviousRecipeId, "stable parent recipe IDs retain their catalog order");
        PreviousRecipeId = Entry.RecipeId;
        ++ClassCounts[static_cast<size_t>(Entry.WeightClass)];
        FactionsSeen |= (Entry.Loadout.Chassis().Technology == Armory::EFaction::Clan ? 2 : 1);
        if (std::strstr(Entry.Era, "2014") != nullptr) ++PreClanCount;

        const auto Metrics = Evaluate2017Build(Entry.Loadout);
        if (!Entry.Loadout.IsDeployable() || !Metrics.bDeployable)
            std::printf("  Invalid build: %s (tons=%.2f/%d fits=%d)\n",
                Entry.Name, Entry.Loadout.TotalTons(), Entry.Loadout.Chassis().MaxTons,
                Entry.Loadout.CriticalFit().bFits ? 1 : 0);
        Check(Entry.Loadout.IsDeployable() && Metrics.bDeployable, Entry.Name);
        if (Entry.Loadout.HasChassisUpgrades())
            Check(Entry.Loadout.UsesDoubleSinks(), "Upgradeable competitive build uses Double Heat Sinks");
        Check(Entry.Loadout.WeaponCount() >= 2, "Competitive build mounts a real weapon suite");
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto& Fit = Entry.Loadout;
            if (MechChassis::HasSeparateRearArmor(Region))
                Check(Fit.Armor(Region, true) == 1 && Fit.Armor(Region) == Fit.ArmorCap(Region) - 1,
                      "full torso armor with one point on the rear");
            if (Region == ERegion::Cockpit)
                Check(Fit.Armor(Region) == Fit.ArmorCap(Region), "full cockpit armor");
        }
    }
    Check(*std::min_element(ClassCounts.begin(), ClassCounts.end()) >= 3, "12v12 can draw three distinct parents per class");
    Check(FactionsSeen == 0x3 && PreClanCount > 0, "the roster covers both factions and pre-Clan competition");

    for (const char* Name : {"JR7-O Oxide 4xSRM4", "JR7-IIC-A 6xcSPL", "ACH-Prime 6xcSPL",
                             "NVA-Prime 12xcSPL", "LCT-1E 6xSPL Knife", "JR7-IIC 2xcSRM6 + cSRM4",
                             "CPLT-A1 4xSRM6 Splat"})
        Check(FindBuildIndex(Roster, Name) == -1, "short-range-only parent is outside the active roster");
    const int Timber = FindBuildIndex(Roster, "TBR 2xcLPL 4xcERML");
    Check(Timber >= 0 && Roster[Timber].RecipeId == 10, "Timber Wolf duel retains its historical recipe ID");
    const int LongRangeTimber = FindBuildIndex(Roster, "TBR 4xcERLL");
    Check(LongRangeTimber >= 0 && Roster[LongRangeTimber].RecipeId == 80 &&
          Roster[LongRangeTimber].Groups.Has(7, 1) && Roster[LongRangeTimber].Groups.Has(8, 1) &&
          Roster[LongRangeTimber].Groups.Has(9, 2) && Roster[LongRangeTimber].Groups.Has(11, 2),
          "four ER larges use two symmetric shoulder banks");
    const int Dire = FindBuildIndex(Roster, "DWF-S 3xcGauss + 3xcERLL");
    Check(Dire >= 0 && Roster[Dire].RecipeId == 81 &&
          Roster[Dire].Groups.Size(6) == 2 && Roster[Dire].Groups.Has(1, 6) &&
          Roster[Dire].Groups.Has(4, 6) && Roster[Dire].Groups.Has(8, 5),
          "triple Gauss uses the tested pair and single banks");

    const int Locust = FindBuildIndex(Roster, "LCT-1E 6xML Poker");
    Check(Locust >= 0, "medium-laser Locust remains eligible for Canyon");
    if (Locust >= 0)
    {
        auto Fit = Roster[Locust].Loadout;
        int Last = -1;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (Fit.WeaponAt(Mount))
            {
                Check(Fit.SetWeapon(Mount, Armory::ISSmallPulse.Id), "install short-range test weapon");
                Last = Mount;
            }
        Check(!CanDamageAtCanyonRange(Fit), "short-range-only payload stays out of Canyon");
        Check(!IsCompetitiveVariant(Roster[Locust], Fit, BuildTacticalGroups(Fit)),
              "a generated variant without a damaging ranged weapon is rejected");
        Check(Last >= 0 && Fit.SetWeapon(Last, Armory::ISMediumLaser.Id) && CanDamageAtCanyonRange(Fit),
              "a ranged backup in falloff keeps a mixed fit eligible");
    }

    const int Cataphract = FindBuildIndex(Roster, "CTF-3D Gauss + 2xERPPC");
    Check(Cataphract >= 0, "Canyon jump fixture includes the Cataphract");
    if (Cataphract >= 0)
    {
        const auto& Fit = Roster[Cataphract].Loadout;
        Check(Armory::SameId(Fit.ItemIdAt(2), Armory::ISGaussRifle.Id) &&
              Armory::SameId(Fit.ItemIdAt(3), Armory::ISERPPC.Id) &&
              Armory::SameId(Fit.ItemIdAt(5), Armory::ISERPPC.Id),
              "jump Cataphract carries the Gauss in its arm and both ER PPCs in its shoulders");
    }

    bool Rejected = false;
    try
    {
        Detail::MakeMetaBuild(Armory::LocustStock, 190, 0, {&Armory::GaussRifle});
    }
    catch (const std::logic_error&) { Rejected = true; }
    Check(Rejected, "an unmountable recipe reports an error instead of deploying a substitute");

    // Verify evolutionary MechLab mutator preserves deployability across 50 random mutations
    FRandom Rng(2017);
    Armory::FLoadout Evolving = Roster.front().Loadout;
    for (int Step = 0; Step < 50; ++Step)
    {
        Evolving = Mutate2017Build(Evolving, Rng);
        Check(Evolving.IsDeployable() && CanDamageAtCanyonRange(Evolving),
              "mutated Canyon build remains deployable and can reach 400 m");
    }
}

void TestLockedArmorAndFitSplits()
{
    const auto& Pool = GetCanyonFitPool();
    const auto& Historical = GetCurated2017Roster();
    std::vector<int> Train, Held;
    for (int I = 0; I < Pool.ParentCount; ++I)
    {
        const auto& Original = Historical[I].Loadout;
        const auto& Parent = Pool.Builds[I].Loadout;
        for (auto R : MechChassis::AllRegions)
        {
            Check(Parent.Armor(R, false) == Original.Armor(R, false) &&
                  Parent.Armor(R, true) == Original.Armor(R, true),
                  "training parent armor matches live curated armor exactly");
        }
        Train.push_back(I);
        Train.insert(Train.end(), Pool.TrainingVariants[I].begin(), Pool.TrainingVariants[I].end());
        Held.insert(Held.end(), Pool.HeldOutVariants[I].begin(), Pool.HeldOutVariants[I].end());
        for (const auto* Split : {&Pool.TrainingVariants[I], &Pool.HeldOutVariants[I]})
            for (int V : *Split)
            {
                const auto& Fit = Pool.Builds[V].Loadout;
                Check(CanDamageAtCanyonRange(Fit) && Pool.Builds[V].RecipeId == Pool.Builds[I].RecipeId,
                      "training and held-out variants pass the same range screen and retain their parent ID");
                int Changes = (Fit.GetEngine() != Parent.GetEngine()) + (Fit.GetSinkCount() != Parent.GetSinkCount());
                for (int M = 0; M < Armory::SocketCount; ++M)
                {
                    if (Fit.WeaponIndex(M) == Parent.WeaponIndex(M)) continue;
                    ++Changes;
                    const auto* Before = Parent.WeaponAt(M);
                    const auto* After = Fit.WeaponAt(M);
                    Check(Before && After && IsValidWeaponSwap(*Before, *After),
                          "weapon swap variant rejects TAG/utility and severe mass downgrades");
                }
                Check(Fit.SameChassis(Parent) && Fit.IsDeployable() && Changes == 1, "exactly one legal equipment change");
                Check(IsCompetitiveVariant(Pool.Builds[I], Fit, Pool.Builds[V].Groups),
                      "variant meets avoidable-underweight, heat, and group competitiveness rules");
                for (auto R : MechChassis::AllRegions)
                    Check(Fit.Armor(R) == Parent.Armor(R) && Fit.Armor(R,true) == Parent.Armor(R,true),
                          "variant inherits its parent's entire armor layout");
            }
    }
    // Direct rejection checks for utility swaps, severe mass downgrades, excessive underweight, and bad groups.
    Check(IsUtilityWeapon(Armory::TAG) && IsUtilityWeapon(Armory::ClanTAG) &&
          IsUtilityWeapon(Armory::NarcBeacon) && IsUtilityWeapon(Armory::ClanNarcBeacon),
          "TAG and NARC are classified as utility weapons");
    Check(!IsUtilityWeapon(Armory::ISMachineGun) && !IsUtilityWeapon(Armory::MachineGun) &&
          !IsUtilityWeapon(Armory::ISSmallLaser),
          "combat weapons including MGs and small lasers are not filtered as utility");
    Check(!IsValidWeaponSwap(Armory::ISMediumLaser, Armory::TAG) &&
          !IsValidWeaponSwap(Armory::ERMediumLaser, Armory::ClanTAG) &&
          !IsValidWeaponSwap(Armory::ISSRM4, Armory::NarcBeacon),
          "utility weapon swaps are rejected");
    Check(!IsValidWeaponSwap(Armory::MediumPulseLaser, Armory::ClanERMicro) &&
          !IsValidWeaponSwap(Armory::ISSRM6, Armory::ISSRM2),
          "severe mass-gutting weapon swaps are rejected");
    // Verify avoidable-underweight rejection on a light parent without rebalancing hidden equipment.
    for (int I = 0; I < Pool.ParentCount; ++I)
    {
        if (Pool.Builds[I].Loadout.Chassis().MaxTons > 35) continue;
        auto Underweight = Pool.Builds[I].Loadout;
        bool bDropped = false;
        if (Underweight.HasChassisUpgrades() && Underweight.SetSinkCount(Underweight.GetSinkCount() - 1))
            bDropped = (Pool.Builds[I].Loadout.TotalTons() - Underweight.TotalTons()) >
                std::min(2.0, 0.03 * Underweight.Chassis().MaxTons) + 1.e-6;
        if (!bDropped)
        {
            Underweight = Pool.Builds[I].Loadout;
            auto Eng = Underweight.GetEngine();
            for (int Rating = Eng.Rating - 5; Rating >= Underweight.Chassis().MinEngineRating; Rating -= 5)
            {
                if (Underweight.SetEngine({Eng.Type, Rating}) &&
                    (Pool.Builds[I].Loadout.TotalTons() - Underweight.TotalTons()) >
                    std::min(2.0, 0.03 * Underweight.Chassis().MaxTons) + 1.e-6)
                {
                    bDropped = true;
                    break;
                }
            }
        }
        if (bDropped)
        {
            Check(!IsCompetitiveVariant(Pool.Builds[I], Underweight, BuildTacticalGroups(Underweight)),
                  "excessive avoidable underweight drop on a light mech is rejected");
            break;
        }
    }
    // Verify mixed Gauss + non-Gauss weapon group rejection and ungrouped-mount rejection.
    for (int I = 0; I < Pool.ParentCount; ++I)
    {
        bool bHasGauss = false, bHasOther = false;
        for (int M = 0; M < Armory::SocketCount; ++M)
            if (const auto* W = Pool.Builds[I].Loadout.WeaponAt(M))
            {
                if (W->Projectile.Charge > 0.) bHasGauss = true;
                else bHasOther = true;
            }
        if (!bHasGauss || !bHasOther) continue;
        auto MixedGroups = Pool.Builds[I].Groups;
        for (int M = 0; M < Armory::SocketCount; ++M)
            if (Pool.Builds[I].Loadout.WeaponAt(M)) MixedGroups.Members[static_cast<std::size_t>(M)] = 1u;
        Check(!IsCompetitiveVariant(Pool.Builds[I], Pool.Builds[I].Loadout, MixedGroups),
              "variant mixing Gauss and non-Gauss in one weapon group is rejected");
        auto MissingGroup = Pool.Builds[I].Groups;
        MissingGroup.Members.fill(0);
        Check(!IsCompetitiveVariant(Pool.Builds[I], Pool.Builds[I].Loadout, MissingGroup),
              "variant with ungrouped weapons is rejected");
        break;
    }
    for (const auto& Case : TransferCases)
    {
        const int P = FindBuildIndex(Historical, Case.ParentName);
        Check(P >= 0 && !Pool.HeldOutVariants[P].empty(), "each focus build has its reserved held-out swap");
        if (P < 0 || Pool.HeldOutVariants[P].empty()) continue;
        const auto& Parent = Pool.Builds[P].Loadout;
        const auto& Fit = Pool.Builds[Pool.HeldOutVariants[P].front()].Loadout;
        bool Found = false;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto* Before = Parent.WeaponAt(Mount);
            const auto* After = Fit.WeaponAt(Mount);
            if (Before && After && Armory::SameId(Before->Id, Case.OriginalWeapon) &&
                Armory::SameId(After->Id, Case.Replacement)) Found = true;
        }
        Check(Found, "the focus benchmark uses the designated weapon swap");
    }
    for (int H : Held)
        for (int T : Train)
            Check(!SameTrialFit(Pool.Builds[H].Loadout, Pool.Builds[T].Loadout), "held-out fit never enters training");

    FCanyonMap Map;
    int MixedEpisodes = 0;
    for (int Ep = 0; Ep < 100; ++Ep)
    {
        const uint64_t Seed = 1703ull + Ep;
        FCanyonArenaSim Original(&Map, Seed, Pool.Builds), Mixed(&Map, Seed, Pool.Builds);
        ResetTrainingMatch(Original, Pool, 2, true, Ep, 0, Seed);
        ResetTrainingMatch(Mixed, Pool, 2, true, Ep, 20, Seed);
        int Substitutions[2]{};
        for (int M = 0; M < 4; ++M)
        {
            const auto& A = Original.GetMechs()[M];
            const auto& B = Mixed.GetMechs()[M];
            const int P = FindBuildIndex(Historical, A.Build.Name);
            Check(P >= 0 && Armory::SameId(A.Build.Name, B.Build.Name) && Length(B.Position - A.Position) == 0.,
                  "paired rollouts keep the parent, side and drop position");
            if (P < 0 || SameTrialFit(A.Build.Loadout,B.Build.Loadout)) continue;
            const auto& Choices = Pool.TrainingVariants[P];
            Check(std::any_of(Choices.begin(), Choices.end(), [&](int I)
                  { return SameTrialFit(B.Build.Loadout,Pool.Builds[I].Loadout); }), "only training variants are sampled");
            ++Substitutions[B.Team];
        }
        Check(Substitutions[0] == Substitutions[1] && Substitutions[0] <= 1, "balanced substitutions on both lances");
        MixedEpisodes += Substitutions[0] != 0;
    }
    Check(MixedEpisodes == 20, "20% mixture changes exactly twenty of one hundred paired episodes");
}

void TestFitRangeAndContact()
{
    FCanyonMap Map;
    Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");
    const auto& Pool = GetCanyonFitPool();
    const auto Build = [&](const char* Name) { return FindBuildIndex(Pool.Builds, Name); };
    const int PulseLight = Build("FS9-S 5xMPL"), Raven = Build("RVN-3L 2xERLL Sniper");
    const int Assault = Build("WHK-Prime 4xcERPPC");
    if (PulseLight < 0 || Raven < 0 || Assault < 0) { Check(false, "fit-range fixture exists"); return; }
    FCanyonArenaSim Sim(&Map, 3, Pool.Builds);
    auto Prepare = [&](int Friendly, int Enemy)
    {
        const std::vector<int> Fits = {Friendly, Enemy};
        Sim.ResetMatch(1, true, &Fits);
        auto& Self = Sim.GetMechsMutable()[0];
        auto& Target = Sim.GetMechsMutable()[1];
        // Fix the same 350 m direct contact for each controller. The selector and the command layer still run normally.
        Self.LegYaw = Self.TorsoYaw = 0.;
        Target.Position = Self.Position + FVec{35000., 0., 0.};
        Self.EnemySeenDirect[1] = true;
        Self.SensorContact[1] = true;
        Self.DelayedEnemyPos[1] = Target.Position;
        Self.LastEnemySeenTime[1] = Sim.GetTime();
        Self.SelectedEnemyIdx = 1;
    };
    std::array<float,kObsDim> Obs{};
    for (int Id : {PulseLight,Assault})
    {
        Prepare(Raven, Id);
        auto& Self = Sim.GetMechsMutable()[0];
        Self.Scans[1] = {};
        Sim.Observe(0,Obs.data());
        Check(Obs[kLegacyObsDim] == 0.f, "unidentified primary contact has unknown tonnage");
        Self.Scans[1].ContactLevel = 3;
        Sim.Observe(0,Obs.data());
        Check(std::abs(Obs[kLegacyObsDim] - Pool.Builds[Id].Loadout.Chassis().MaxTons / 100.) < 1.e-5,
              "HUD identification reveals primary chassis tonnage");
    }
    Prepare(PulseLight, Assault);
    const auto Pulse = FCanyonHeuristicTeacher::Decide(Sim,0,0.);
    Prepare(Raven, Assault);
    const auto Sniper = FCanyonHeuristicTeacher::Decide(Sim,0,0.);
    Check(Pulse.MoveForward > 0. && Sniper.MoveForward < 0., "short- and long-range light fits make opposite range choices at 350 m");

    const std::vector<int> Group = {Raven, PulseLight, PulseLight, Assault};
    Sim.ResetMatch(2, true, &Group);
    auto& Viewer = Sim.GetMechsMutable()[0];
    auto& Hidden = Sim.GetMechsMutable()[2];
    auto& Seen = Sim.GetMechsMutable()[3];
    Sim.GetMechsMutable()[1].SelectedEnemyIdx = -1;
    Viewer.EnemySeenDirect.fill(false);
    Viewer.EnemySpottedByAlly.fill(false);
    Viewer.LastEnemySeenTime.fill(-100.);
    Hidden.Position = Viewer.Position + FVec{2000., 0., 0.};
    Seen.Position = Viewer.Position + FVec{85000., 0., 0.};
    Viewer.EnemySeenDirect[3] = true;
    Viewer.LastEnemySeenTime[3] = Sim.GetTime();
    Viewer.DelayedEnemyPos[3] = Viewer.Position + FVec{35000., 0., 0.};
    const auto KnownTrack = FCanyonHeuristicTeacher::Decide(Sim, 0, Sim.GetTime());
    Hidden.Position = Viewer.Position + FVec{120000., 0., 0.};
    Seen.Position = Viewer.Position + FVec{6000., 0., 0.};
    const auto Moved = FCanyonHeuristicTeacher::Decide(Sim, 0, Sim.GetTime());
    Check(KnownTrack.MoveForward < 0.f && Moved.MoveForward == KnownTrack.MoveForward &&
          KnownTrack.FireChoice == Moved.FireChoice && KnownTrack.AimChoice == Moved.AimChoice,
          "teacher follows the same visible sampled range regardless of unsensed positions");

    for (int Id : {PulseLight,Assault})
    {
        Prepare(Id, Assault);
        auto& Self = Sim.GetMechsMutable()[0];
        FTacticalAction Retreat{};
        Retreat.MoveForward = -1.f;
        Retreat.FireChoice = 0;
        const auto Reverse = Sim.TranslateTacticalAction(Self, Retreat, FCanyonArenaSim::PhysicsDt);
        Retreat.FireChoice = 4;
        const auto Sprint = Sim.TranslateTacticalAction(Self, Retreat, FCanyonArenaSim::PhysicsDt);
        Check(Reverse.Drive < 0. && Sprint.Drive > 0. && !Sprint.Trigger && !Sprint.TappedGroups,
              "a retreat can back away or turn and sprint while holding fire");
    }
}

void TestLongRangeTargetIdentification()
{
    FCanyonMap Map;
    Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");
    const auto& Pool = GetCanyonFitPool();
    const int Index = FindBuildIndex(Pool.Builds, "RVN-3L 2xERLL Sniper");
    if (Index < 0) { Check(false, "long-range scan fixture exists"); return; }
    const std::vector<int> Fits = {Index, Index};
    for (uint64_t Seed = 1; Seed <= 256; ++Seed)
    {
        FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
        Sim.ResetMatch(1,true,&Fits);
        const auto& Mechs = Sim.GetMechs();
        const auto& Viewer = Mechs.front();
        const double RangeCm = Length2D(Viewer.Position - Mechs[1].Position);
        if (!Viewer.EnemySeenDirect[1] || RangeCm < 52500. || RangeCm > 72500.) continue;
        // Keep the scanner facing the target through the full seven-second scan.
        for (auto& Mech : Sim.GetMechsMutable())
        {
            Mech.Arsenal.Groups.Members.fill(0);
            Mech.LegYaw = YawOf(Mechs[1 - Mech.Index].Position - Mech.Position);
        }
        std::vector<FTacticalAction> Hold(2);
        for (int I = 0; I < 18; ++I) Sim.Step(Hold);
        const double AtThreeSeconds = Viewer.Scans[1].Fraction;
        for (int I = 0; I < 30; ++I) Sim.Step(Hold);
        if (!Viewer.EnemySeenDirect[1] || Viewer.Scans[1].Elapsed < 7.) continue;
        Check(AtThreeSeconds > 0.3 && AtThreeSeconds < 0.55, "a 500m+ scan uses the seven-second range band");
        Check(Viewer.Scans[1].Fraction == 1., "a continuously selected distant target eventually reveals its paperdoll");
        return;
    }
    Check(false, "found a continuous scan fixture past 500 m");
}

void TestTeammateContacts()
{
    FCanyonMap Map;
    const auto& Roster = GetCurated2017Roster();
    const int Id = FindBuildIndex(Roster, "CPLT-C1 LRM Support");
    if (Id < 0) { Check(false, "team contact fixture exists"); return; }
    const auto& Fit = Roster[Id];
    // The east flank of the portable map has a clear north-south sight line. The receiver
    // is over 1.5 km west, well beyond personal visual range of both enemies.
    auto Ground = [&](double X, double Y) { return FVec{X, Y, Map.FloorHeightCm(X, Y)}; };
    const auto TargetAt = Ground(75321., 45123.);
    const auto ReceiverAt = Ground(-80300., 15200.);
    std::vector<FTacticalAction> Hold(4);

    for (auto Mode : {ECanyonComms::Off, ECanyonComms::ROnly, ECanyonComms::Callouts})
    {
        FCanyonArenaSim Sim(&Map, 71931);
        Sim.TeamComms[0] = Mode;
        Sim.ResetMatch(2);
        auto& Mechs = Sim.GetMechsMutable();
        auto Place = [&](int I, FVec Pos, double Yaw)
        {
            Mechs[I].Init(I, I / 2, Fit, Pos, Yaw, MechBot::FSkill::Regular(), 1707 + I);
            Mechs[I].Arsenal.Groups.Members.fill(0);
        };
        Place(0, ReceiverAt, YawOf(TargetAt - ReceiverAt));
        Place(1, Ground(75000., -45100.), 90.);
        Place(2, TargetAt, 0.);
        Place(3, Ground(84000., 89500.), 0.);
        auto& Receiver = Mechs[0];
        auto& Scout = Mechs[1];
        auto& Target = Mechs[2];
        Sim.Step(Hold);
        Check(Scout.EnemySeenDirect[2] && !Scout.SensorContact[2] && !Receiver.EnemySeenDirect[2],
              "the scout visually sees the 900 m target outside R range while its teammate is blind");
        Check(!Receiver.EnemySpottedByAlly[2], "a visual report outside 800 m cannot turn into an R spot");
        if (Mode != ECanyonComms::Callouts)
        {
            Check(Receiver.LastEnemySeenTime[2] < 0. && Sim.AlliedFocusTarget(Receiver) < 0,
                  "with voice disabled, an outside-sensor-range sighting is private");
            Place(1, Ground(75000., 19100.), 90.);
            for (int I = 0; I < 52; ++I) Sim.Step(Hold);
            const bool Share = Mode == ECanyonComms::ROnly;
            Check(Scout.SensorContact[2] && Scout.SelectedEnemyIdx == 2 && Receiver.EnemySpottedByAlly[2] == Share,
                  "the R channel requires an operational scout with a selected personal sensor return");
            Check(!Sim.HasScannedPaperdoll(Receiver, 2) && Receiver.SelectedEnemyIdx == -1 &&
                  (Sim.AlliedFocusTarget(Receiver) == 2) == Share,
                  "allied focus can guide the receiver without selecting or scanning the hidden mech");
            std::array<float, kObsDim> Obs{};
            Sim.Observe(0, Obs.data());
            Check(Obs[46] == 1.f && (Obs[68] == 1.f) == Share, "muting enemy reports preserves the friendly position");
            Scout.LegYaw += 180.;
            Scout.TorsoYaw = Scout.WeaponYaw = 0.f;
            Sim.Step(Hold);
            Check(!Scout.EnemySeenDirect[2] && !Scout.SensorContact[2] && !Receiver.EnemySpottedByAlly[2] &&
                  !Sim.HasScannedPaperdoll(Receiver, 2), "turning the only scout away breaks the live R report and readout");
            continue;
        }

        const auto Report = Receiver.DelayedEnemyPos[2];
        const double Stamp = Receiver.LastEnemySeenTime[2];
        Check(Sim.IsRadioOnlyTrack(Receiver, 2) && Stamp >= 0. && Receiver.SelectedEnemyIdx < 0,
              "a scout can give a covered teammate a target to approach without a sensor lock");
        Check(std::fmod(Report.X, Sim.CalloutGridCm) == 0. && std::fmod(Report.Y, Sim.CalloutGridCm) == 0. &&
              Report.X != Target.Position.X && Length(Receiver.DelayedEnemyVel[2]) == 0.,
              "a voice report contains a map-grid location and no live velocity");
        Check(!Sim.HasIdentifiedContact(Receiver, 2) && !Sim.HasScannedPaperdoll(Receiver, 2) &&
              Receiver.MissileLockFraction == 0. && !Mechs[3].LastTrackFromCallout[2],
              "radio alone cannot grant identity, armor, or missile lock or reach the opposing team");
        std::array<float, kObsDim> Before{}, After{};
        Sim.Observe(0, Before.data());
        const auto Aim = Sim.TranslateTacticalAction(Receiver, Hold[0], Sim.PhysicsDt);
        Target.Position = Ground(78243., 48912.);
        Target.LegYaw += 80.;
        Target.TorsoYaw = 50.f;
        Sim.Observe(0, After.data());
        const auto Moved = Sim.TranslateTacticalAction(Receiver, Hold[0], Sim.PhysicsDt);
        Check(Before == After && Before[67] == 0.f && Before[68] == 0.f && Before[71] > 0.f &&
              Before[92] == 0.f && Aim.DesiredYaw == Moved.DesiredYaw && Aim.DesiredPitch == Moved.DesiredPitch,
              "the actor and aim controller cannot see the hidden target move or twist between reports");
        Sim.Step(Hold);
        Check(Receiver.LastEnemySeenTime[2] == Stamp && Receiver.DelayedEnemyPos[2].X == Report.X,
              "the receiver keeps the original position and timestamp between radio calls");
        for (int I = 0; I < 7; ++I) Sim.Step(Hold);
        Check(Receiver.LastEnemySeenTime[2] > Stamp && Receiver.DelayedEnemyPos[2].X != Report.X,
              "a fresh personal sighting can update the next map callout");

        const double LastReport = Receiver.LastEnemySeenTime[2];
        Place(1, Ground(-81000., 18000.), 0.);
        for (int I = 0; I < 78; ++I) Sim.Step(Hold);
        Sim.Observe(0, After.data());
        Check(Receiver.LastEnemySeenTime[2] == LastReport && Scout.LastEnemySeenTime[2] < 0. &&
              Sim.SelectTargetForAction(Receiver, 0, -1) < 0 && After[71] == 0.f,
              "allies cannot rebroadcast a stale sighting and it ages out of the pilot's target choices");
    }
}

void TestCanyonRidgeCoverAndAlliedLrmSpot()
{
    FCanyonMap Map;
    Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");

    FCanyonArenaSim Sim(&Map, 42);
    const auto& Roster = Sim.GetRoster();
    const int CpltIdx = FindBuildIndex(Roster, "CPLT-C1 LRM Support");
    const int LctIdx = FindBuildIndex(Roster, "LCT-1E 6xML Poker");
    const int StkIdx = FindBuildIndex(Roster, "STK-3F 4xPPC");
    const int CnIdx = FindBuildIndex(Roster, "CN9-A AC10 Zombie");
    if (std::min({CpltIdx, LctIdx, StkIdx, CnIdx}) < 0) { Check(false, "ridge fixtures exist"); return; }

    const std::vector<int> Builds = {CpltIdx, LctIdx, StkIdx, CnIdx};
    Sim.ResetMatch(2, true, &Builds);
    auto& Mechs = Sim.GetMechsMutable();

    // Place CPLT-C1 behind a Canyon rock pillar / ridge so direct LoS to Enemy 2 is blocked,
    // while LCT-1E flanker has clear direct LoS to Enemy 2 and holds 'R' spot!
    // In ProceduralCanyonFallback, pillar is at (14000, 15000); find or construct an occluded pair.
    bool bPlacedBehindCover = false;
    if (!Map.IsLoadedFrom2017Survey())
    {
        Mechs[0].Position = {9000., 15000., Map.FloorHeightCm(9000., 15000.)};   // CPLT-C1 behind pillar
        Mechs[2].Position = {19500., 15000., Map.FloorHeightCm(19500., 15000.)}; // STK-3F on other side (305m -> >180m LRM min!)
        Mechs[0].Position = {-12000., 15000., Map.FloorHeightCm(-12000., 15000.)}; // 315m across pillar at (14000,15000)
        Mechs[1].Position = {19500., 5000., Map.FloorHeightCm(19500., 5000.)};   // LCT-1E spotter with clear flank LoS!
        bPlacedBehindCover = !Map.HasLineOfSight(Mechs[0].Eye(), Mechs[2].RegionCenter(ERegion::Hull)) &&
                             Map.HasLineOfSight(Mechs[1].Eye(), Mechs[2].RegionCenter(ERegion::Hull));
    }
    else
    {
        // Search retail Canyon Network around Theta for a true ridge-occluded LRM + clear flank spotter configuration
        const FVec Theta = Map.ThetaObjective();
        for (int Try = 0; Try < 200 && !bPlacedBehindCover; ++Try)
        {
            const double A = Try * 0.31;
            const FVec P0 = Map.FindNearestWalkable(Theta.X + std::cos(A) * 22000., Theta.Y + std::sin(A) * 22000.);
            const FVec P2 = Map.FindNearestWalkable(Theta.X - std::cos(A) * 22000., Theta.Y - std::sin(A) * 22000.);
            const FVec P1 = Map.FindNearestWalkable(P2.X + std::sin(A) * 14000., P2.Y - std::cos(A) * 14000.);
            Mechs[0].Position = P0;
            Mechs[2].Position = P2;
            Mechs[1].Position = P1;
            if (!Map.HasLineOfSight(Mechs[0].Eye(), Mechs[2].RegionCenter(ERegion::Hull)) &&
                Map.HasLineOfSight(Mechs[1].Eye(), Mechs[2].RegionCenter(ERegion::Hull)) &&
                Map.ClearParabolicArc(Mechs[0].Eye(), Mechs[2].RegionCenter(ERegion::Hull), 3200.0))
            {
                bPlacedBehindCover = true;
            }
        }
    }
    Check(bPlacedBehindCover, "Found authentic Canyon ridge occlusion with clear flanker R-spot");

    // The Locust spots the target from the flank. The Catapult needs a direct sightline before attacking it.
    Mechs[0].LegYaw = YawOf(Mechs[2].Position - Mechs[0].Position);
    Mechs[1].LegYaw = YawOf(Mechs[2].Position - Mechs[1].Position);
    Mechs[3].Position = Map.FindNearestWalkable(-90000., -90000.); // Keep Enemy 3 far away

    std::vector<FTacticalAction> Actions(4);
    Actions[1].TargetChoice = 0; // Spotter locks nearest (Enemy 2)
    Mechs[1].Arsenal.Groups.Members.fill(0); // Keep the scout's reticle on the target while the Catapult fires alone.
    Actions[1].FireChoice = 1;
    Actions[0].TargetChoice = 1; // CPLT-C1 selects AllyFocusTarget!
    Actions[0].FireChoice = 1;
    Actions[2].FireChoice = 0;
    Actions[3].FireChoice = 0;

    for (int Step = 0; Step < 10; ++Step) Sim.Step(Actions);
    Check(Mechs[0].EnemySpottedByAlly[2] && !Mechs[0].EnemySeenDirect[2] && Mechs[0].NavigationContact == 2,
          "the Catapult can navigate using the Locust's contact beyond the ridge");
    Check(Mechs[0].SelectedEnemyIdx < 0 && Mechs[0].MissileLockFraction == 0. && Mechs[0].EnemyDamageDealt == 0.,
          "the Catapult cannot acquire or fire on the spotted enemy through the ridge");

    bool bFoundSightline = false;
    const FVec Victim = Mechs[2].Position;
    const double Flank = YawOf(Mechs[1].Position - Victim);
    for (int Angle = 30; Angle < 330 && !bFoundSightline; Angle += 15)
    {
        const FVec P = Victim + Direction(Flank + Angle, 0.) * 30000.;
        Mechs[0].Position = Map.FindNearestWalkable(P.X, P.Y);
        if (!Map.HasLineOfSight(Mechs[0].Eye(), Mechs[2].RegionCenter(ERegion::Hull))) continue;
        Mechs[0].LegYaw = YawOf(Victim - Mechs[0].Position);
        Mechs[0].TorsoYaw = Mechs[0].WeaponYaw = 0.;
        bFoundSightline = true;
    }
    Check(bFoundSightline, "found a clear adjacent flank for the Catapult");
    for (int Step = 0; Step < 48; ++Step) Sim.Step(Actions);

    Check(Mechs[0].EnemyDamageDealt > 8.0, "CPLT-C1 landed LRM damage once it obtained a sightline");
    Check(Mechs[1].SpotAssistDamage > 8.0, "Flanking Locust spotter earned allied R-spot assist credit");
    Check(Mechs[0].FocusFireDamageDealt > 8.0, "CPLT-C1 earned focus-fire credit on teammate's spotted target");
}

void TestCanyonRoutePlanning()
{
    FCanyonMap Map;
    Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");

    // Routes between sampled bowl and full-map spawns: found, walkable leg by leg, and ending on the goal.
    FCanyonNavigator Navigator;
    FRandom Rng(31);
    std::vector<FVec> Route;
    int Found = 0, Walkable = 0;
    for (int I = 0; I < 12; ++I)
    {
        std::vector<FCanyonSpawnPoint> A, B;
        Map.SampleTeamSpawns(Rng, 2, I % 3 == 0, A, B);
        const FVec From = A[0].Location, To = B[0].Location;
        if (!Navigator.FindRoute(Map, From, To, Route) || Route.empty()) continue;
        ++Found;
        bool bWalkable = Length2D(Route.back() - To) < 100.;
        FVec Previous = From;
        double Length = 0.;
        for (const FVec& Point : Route)
        {
            bWalkable &= Map.IsWalkLineClear(Previous, Point);
            Length += Length2D(Point - Previous);
            Previous = Point;
        }
        Walkable += bWalkable && Length >= Length2D(To - From) - 1. ? 1 : 0;
    }
    Check(Found == 12, "Route planner finds a route between every sampled pair of Canyon spawns");
    Check(Walkable == 12, "Every planned route leg is walkable and the route ends on its goal");

    // Lances dropped across the full map, steering by the planner toward the objective and each other, reach contact.
    int Contact = 0;
    for (int M = 0; M < 6; ++M)
    {
        FCanyonArenaSim Sim(&Map, 2000ull + static_cast<uint64_t>(M) * 7919ull);
        Sim.ResetMatch(2, false);
        std::vector<FTacticalAction> Acts(4);
        double Dealt = 0.;
        while (!Sim.IsDone() && Dealt <= 0.)
        {
            for (int I = 0; I < 4; ++I)
                if (Sim.GetMechs()[static_cast<std::size_t>(I)].Alive())
                    Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
            Sim.Step(Acts);
            Dealt = 0.;
            for (const auto& Mech : Sim.GetMechs()) Dealt += Mech.EnemyDamageDealt;
        }
        Contact += Dealt > 0. ? 1 : 0;
    }
    Check(Contact == 6, "Teacher lances spawned across the full Canyon map reach weapons contact");
}

void TestTrainedNeuralPilot2v2Match()
{
    FCanyonMap Map;
    Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");
    const FNeuralPolicyWeights Policy = LoadEmbeddedCanyonPolicy();

    int NonLossMatches = 0;
    double TotalTeamDamage = 0., TotalFriendlyFire = 0.;
    for (int M = 0; M < 6; ++M)
    {
        FCanyonArenaSim Sim(&Map, 7000ull + static_cast<uint64_t>(M) * 19ull);
        Sim.ResetMatch(2, true);
        std::vector<FTacticalAction> Acts(4);

        while (!Sim.IsDone())
        {
            for (int I = 0; I < 4; ++I)
            {
                if (!Sim.GetMechs()[static_cast<std::size_t>(I)].Alive()) continue;
                if (I < 2)
                {
                    std::array<float, kObsDim> Obs{};
                    Sim.Observe(I, Obs.data());
                    for (float V : Obs) Check(std::isfinite(V), "Observation floats are finite");
                    Acts[static_cast<std::size_t>(I)] = Policy.Act(Obs.data(), true);
                }
                else
                {
                    // Passive moving target lance
                    Acts[static_cast<std::size_t>(I)].MoveForward = 0.2f;
                    Acts[static_cast<std::size_t>(I)].MoveStrafe = 0.5f;
                    Acts[static_cast<std::size_t>(I)].FireChoice = 0;
                }
            }
            Sim.Step(Acts);
        }

        if (Sim.WinningTeam() == 0) ++NonLossMatches;
        TotalTeamDamage += Sim.GetMechs()[0].EnemyDamageDealt + Sim.GetMechs()[1].EnemyDamageDealt;
        TotalFriendlyFire += Sim.GetMechs()[0].FriendlyDamageDealt + Sim.GetMechs()[1].FriendlyDamageDealt;
    }

    Check(NonLossMatches >= 5, "Neural pilot lance wins >= 5/6 Canyon 2v2 engagements against moving targets");
    Check(TotalTeamDamage > 400.0, "Neural pilot lance deals substantial multi-weapon damage on Canyon Network");
    Check(TotalFriendlyFire < TotalTeamDamage * 0.05, "Neural pilot lance maintains < 5% friendly fire");
}
} // namespace

int main()
{
    TestCurated2017RosterAndExclusions();
    TestLockedArmorAndFitSplits();
    TestFitRangeAndContact();
    TestLongRangeTargetIdentification();
    TestTeammateContacts();
    TestCanyonRidgeCoverAndAlliedLrmSpot();
    TestCanyonRoutePlanning();
    TestTrainedNeuralPilot2v2Match();

    if (Failures == 0)
        std::printf("canyon_ai_tests PASSED\n");
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
