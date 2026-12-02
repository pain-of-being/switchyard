// Headless duels for MechBotBrain.h on an open plain.
//
// Each mech runs the project's own drive curves, torso and arm actuators, arsenal
// (burns, recycle, heat, shutdown), target scan and component damage model. Shots are
// rays from the sight along each mount's aim axis into the target's hit boxes. There is
// no cover unless a test hides the target, so the duels measure gunnery, heat discipline
// and damage spreading. The cases after them pin down single decisions: what a trigger
// press may start, what the pilot may know about the target, and when it twists.

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#include "MechBotBrain.h"
#include "TargetScan.h"

using namespace MechBot;
using MechChassis::DefaultChassis;
using MechChassis::ERegion;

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

constexpr double Step = 1. / 60.;
constexpr double ArenaHalf = 100000.; // 2 km square, like Canyon Network.
constexpr double SensorCm = RangeSensors::DirectRangeCm;

MechChassis::FVec3 ToChassis(FVec V) { return {static_cast<float>(V.X), static_cast<float>(V.Y), static_cast<float>(V.Z)}; }

FVec RotateZ(FVec V, double YawDeg)
{
    const double C = std::cos(Rad(YawDeg)), S = std::sin(Rad(YawDeg));
    return {C * V.X - S * V.Y, S * V.X + C * V.Y, V.Z};
}

struct FMech
{
    FVec Position;
    double LegYaw = 0.;
    double Speed = 0.;
    float TorsoYaw = 0.f, WeaponYaw = 0.f;
    float Pitch = 0.f, WeaponPitch = 0.f;
    bool bArmLocked = false;
    TimberWolf::FArsenal Arsenal;
    MechChassis::FChassisDamageModel Damage;
    double PeakHeatFraction = 0.;
    int Shutdowns = 0;
    bool bWasShutdown = false;
    double DamageDealt = 0.;
    double DamagePotential = 0.;
    std::array<double, MechChassis::RegionCount> Received{};
    RangeSensors::FTargetScan Scan;       // This pilot's information scan of its opponent.
    std::array<int, MountCount> Starts{}; // Firing cycles begun by each mount.
    int Rounds = 0;
    int Missiles = 0;

    FVec TorsoPoint(FVec Local) const
    {
        const FVec Pivot{DefaultChassis.TorsoPivot.X, DefaultChassis.TorsoPivot.Y, DefaultChassis.TorsoPivot.Z};
        return Position + RotateZ(Pivot + RotateZ(Local, TorsoYaw), LegYaw);
    }

    // The same native camera and target points drive the range pawn.
    FVec Eye() const
    {
        const auto Eye = MechChassis::InTorsoFrame(MechChassis::CockpitEye);
        return TorsoPoint({Eye.X, Eye.Y, Eye.Z});
    }

    FVec RegionCenter(ERegion Region) const
    {
        const auto& Def = MechChassis::GetRegionDefinition(DefaultChassis, Region);
        const auto WorldPoint = MechChassis::TargetPoints[MechChassis::ToIndex(Region)];
        if (Def.Frame == MechChassis::EFrame::Root)
            return Position + RotateZ({WorldPoint.X, WorldPoint.Y, WorldPoint.Z}, LegYaw);
        const auto Local = MechChassis::InTorsoFrame(WorldPoint);
        return TorsoPoint({Local.X, Local.Y, Local.Z});
    }

    bool MountOnline(int Mount) const
    {
        return !Damage.IsDisabled(TimberWolf::Hardpoints[static_cast<std::size_t>(Mount)].Region);
    }

    TimberWolf::FOnlineMounts Online() const
    {
        TimberWolf::FOnlineMounts O{};
        for (int I = 0; I < static_cast<int>(O.size()); ++I) O[static_cast<std::size_t>(I)] = MountOnline(I);
        return O;
    }

    FSelf Instruments(double Time) const
    {
        FSelf S;
        S.Time = Time;
        S.Position = Position;
        S.Eye = Eye();
        S.LegYaw = LegYaw;
        S.TorsoYaw = TorsoYaw;
        S.Pitch = Pitch;
        S.WeaponYaw = WeaponYaw;
        S.WeaponPitch = WeaponPitch;
        S.Speed = Speed;
        S.ReadArsenal(Arsenal, Online());
        const auto Rating = HeatSinks();
        S.HeatCapacity = Rating.Capacity;
        S.CoolingPerSecond = Rating.CoolingPerSecond;
        S.bReactorOnline = !Arsenal.Shutdown && !Damage.IsMechDestroyed();
        S.Damage = &Damage;
        return S;
    }

    // As ARangeWalker::UpdateWeapons: full-speed travel takes 0.3 heat/s off the sinks' rating.
    TimberWolf::FHeatSinkPerformance HeatSinks() const
    {
        auto Rating = TimberWolf::HeatSinksFor(Damage);
        Rating.CoolingPerSecond -= .3 * std::clamp(std::abs(Speed) / TimberWolf::ForwardSpeed, 0., 1.);
        return Rating;
    }

    void Walk(double Command, double Steer, double Dt)
    {
        const bool bOnline = !Arsenal.Shutdown && !Damage.IsMechDestroyed();
        const double Throttle = bOnline ? Command : 0.;
        const auto Out = TimberWolf::AdvanceDrive(Speed, Throttle, Dt);
        const double Mobility = Damage.IsDisabled(ERegion::LeftTorso) || Damage.IsDisabled(ERegion::RightTorso) ? .8 : 1.;
        Speed = Out.Speed;
        const double Turn = bOnline ? std::clamp(Steer, -1., 1.) * Out.MaxTurn * Mobility : 0.;
        const FVec Travel = RotateZ({Out.Travel, 0., 0.}, LegYaw + Turn * 0.5);
        LegYaw += Turn;
        const FVec Next = Position + Travel;
        if (std::abs(Next.X) > ArenaHalf || std::abs(Next.Y) > ArenaHalf) Speed = 0.; // Canyon wall.
        else Position = Next;
    }

    void Aim(double Yaw, double PitchGoal, bool bLocked, double Dt)
    {
        if (Arsenal.Shutdown || Damage.IsMechDestroyed()) return;
        bArmLocked = bLocked;
        const float Scale = Damage.IsDisabled(ERegion::LeftTorso) || Damage.IsDisabled(ERegion::RightTorso) ? .8f : 1.f;
        TimberWolf::YawAxis.Advance(TorsoYaw, WeaponYaw, static_cast<float>(Yaw), static_cast<float>(Dt), bLocked, Scale);
        TimberWolf::PitchAxis.Advance(Pitch, WeaponPitch, static_cast<float>(PitchGoal), static_cast<float>(Dt), bLocked, Scale);
    }

    FVec AxisFor(int Mount) const
    {
        const bool bArm = TimberWolf::Hardpoints[static_cast<std::size_t>(Mount)].Region == ERegion::LeftArm ||
            TimberWolf::Hardpoints[static_cast<std::size_t>(Mount)].Region == ERegion::RightArm;
        if (bArm && !bArmLocked) return Direction(LegYaw + WeaponYaw, WeaponPitch);
        return Direction(LegYaw + TorsoYaw, Pitch);
    }
};

// Applies one ray of weapon damage. Returns damage dealt.
double Shoot(FMech& Shooter, FMech& Target, int Mount, double Amount)
{
    const auto Weapon = Shooter.Arsenal.MountedWeapon(Mount);
    if (!Weapon) return 0.;
    const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
    const FVec Start = Shooter.Eye();
    const FVec Axis = Shooter.AxisFor(Mount);
    const FVec End = Start + Axis * (Spec.MaxMeters * 100.);
    const FVec LocalStart = RotateZ(Start - Target.Position, -Target.LegYaw);
    const FVec LocalEnd = RotateZ(End - Target.Position, -Target.LegYaw);
    MechChassis::FSegmentHit Hit;
    const double Meters = Length(Target.RegionCenter(ERegion::Hull) - Start) * .01;
    Shooter.DamagePotential += Amount * TimberWolf::DamageFraction(Spec, Meters);
    if (!MechChassis::IntersectSegment(DefaultChassis, ToChassis(LocalStart), ToChassis(LocalEnd), Target.TorsoYaw, Hit)) return 0.;
    const double Distance = Length(LocalEnd - LocalStart) * Hit.Fraction * .01;
    const float Dealt = static_cast<float>(Amount * TimberWolf::DamageFraction(Spec, Distance));
    if (Dealt <= 0.f) return 0.;
    const auto Facing = MechChassis::GetImpactFacing(ToChassis(LocalEnd - LocalStart), Target.TorsoYaw);
    const auto Result = Target.Damage.ApplyDamage(Hit.Region, Dealt, Facing);
    for (const auto Region : MechChassis::AllRegions)
        if ((Result.ChangedRegions & MechChassis::RegionBit(Region)) && Target.Damage.IsDisabled(Region))
            Target.Arsenal.LoseSection(Region);
    const double Applied = Result.ArmorDamage + Result.StructureDamage;
    Target.Received[MechChassis::ToIndex(Hit.Region)] += Applied;
    Shooter.DamageDealt += Applied;
    return Applied;
}

// One frame of an observer's sensors. The pilot reads the armor its scan had earned by the
// end of the last frame, then the scan advances once, as ARangeWalker's does after its bot.
FTargetView Observe(FMech& Observer, const FMech& Target, double Dt, bool bCovered = false)
{
    FTargetView V;
    const double Distance = Length(Target.RegionCenter(ERegion::Hull) - Observer.Eye());
    V.bDestroyed = Target.Damage.IsMechDestroyed();
    V.bVisible = !bCovered && Distance <= SensorCm;
    V.Position = Target.Position;
    for (const auto Region : MechChassis::AllRegions) V.RegionCenters[MechChassis::ToIndex(Region)] = Target.RegionCenter(Region);
    V.ReadArmor(Observer.Scan, Target.Damage);
    Observer.Scan.Advance(Dt, Distance, V.bVisible);
    return V;
}

// A laser volley is one tap, queued for the arsenal's next fixed step. Stream groups are held.
void Weapons(FMech& Shooter, FMech& Target, const FCommand& Cmd, double Dt)
{
    const auto Rating = Shooter.HeatSinks();
    const bool bTrigger = !Shooter.Damage.IsMechDestroyed();
    Shooter.Arsenal.QueueGroups(Cmd.TappedGroups);
    const auto Out = Shooter.Arsenal.Advance(Dt, Cmd.Trigger, Shooter.Online(), bTrigger, false, Rating);
    for (int Mount = 0; Mount < static_cast<int>(Out.size()); ++Mount)
    {
        const auto& E = Out[static_cast<std::size_t>(Mount)];
        Shooter.Starts[static_cast<std::size_t>(Mount)] += E.Starts;
        Shooter.Rounds += E.Rounds;
        Shooter.Missiles += E.Missiles;
        if (E.BeamDamage > 0.) Shoot(Shooter, Target, Mount, E.BeamDamage);
        for (int Round = 0; Round < E.Rounds; ++Round) Shoot(Shooter, Target, Mount, 0.1);
    }
    if (Shooter.Arsenal.Shutdown && !Shooter.bWasShutdown) ++Shooter.Shutdowns;
    Shooter.bWasShutdown = Shooter.Arsenal.Shutdown;
    Shooter.PeakHeatFraction = std::max(Shooter.PeakHeatFraction, Shooter.Arsenal.Heat / Rating.Capacity);
}

FMech Spawn(FVec Position, double Facing)
{
    FMech M;
    M.Position = Position;
    M.LegYaw = Facing;
    return M;
}

enum class EScript { Dummy, Strafer };

// The range dummy: stands still and sways ±30° at 0.5 rad/s. The strafer circles at
// 60% throttle and sways the same way.
void RunScript(EScript Script, FMech& M, double Time, double Dt)
{
    if (M.Damage.IsMechDestroyed()) return;
    M.TorsoYaw = static_cast<float>(30. * std::sin(Time * 0.5));
    if (Script == EScript::Strafer) M.Walk(0.6, 0.12, Dt);
}

struct FResult
{
    double Time = 0.;
    bool bBotWon = false;
    bool bFinished = false;
    FMech Bot;
    FMech Other;
    FStats Stats;
};

// One frame of the bot against a scripted mech.
FCommand BotFrame(FBrain& Brain, FResult& R, EScript Script, double Time, double Dt, bool bCovered = false)
{
    const auto Cmd = Brain.Update(Dt, R.Bot.Instruments(Time), Observe(R.Bot, R.Other, Dt, bCovered));
    R.Bot.Walk(Cmd.Drive, Cmd.Steer, Dt);
    R.Bot.Aim(Cmd.DesiredYaw, Cmd.DesiredPitch, Cmd.bArmLocked, Dt);
    RunScript(Script, R.Other, Time, Dt);
    Weapons(R.Bot, R.Other, Cmd, Dt);
    return Cmd;
}

using FPrepare = void (*)(FMech& Bot);

FResult VersusScript(EScript Script, const FSkill& Skill, uint64_t Seed, double Meters, double Limit, double Dt = Step,
    FPrepare Prepare = nullptr)
{
    FResult R;
    R.Bot = Spawn({0., 0., 0.}, 0.);
    R.Other = Spawn({Meters * 100., 0., 0.}, 180.);
    if (Prepare) Prepare(R.Bot);
    FBrain Brain(Skill, Seed);
    double Time = 0.;
    for (; Time < Limit; Time += Dt)
    {
        BotFrame(Brain, R, Script, Time, Dt);
        if (R.Other.Damage.IsMechDestroyed()) { R.bFinished = R.bBotWon = true; break; }
    }
    R.Time = Time;
    R.Stats = Brain.GetStats();
    return R;
}

FResult Duel(const FSkill& A, const FSkill& B, uint64_t Seed, double Limit)
{
    FResult R;
    FRandom Place(Seed * 7919u + 3u);
    const double Bearing = Place.Range(0., 360.);
    const double Meters = Place.Range(500., 750.);
    R.Bot = Spawn({0., 0., 0.}, Bearing);
    R.Other = Spawn(Direction(Bearing, 0.) * (Meters * 100.), Bearing + 180.);
    FBrain Left(A, Seed * 2u + 1u), Right(B, Seed * 2u + 2u);
    double Time = 0.;
    for (; Time < Limit; Time += Step)
    {
        const auto CA = Left.Update(Step, R.Bot.Instruments(Time), Observe(R.Bot, R.Other, Step));
        const auto CB = Right.Update(Step, R.Other.Instruments(Time), Observe(R.Other, R.Bot, Step));
        R.Bot.Walk(CA.Drive, CA.Steer, Step);
        R.Other.Walk(CB.Drive, CB.Steer, Step);
        R.Bot.Aim(CA.DesiredYaw, CA.DesiredPitch, CA.bArmLocked, Step);
        R.Other.Aim(CB.DesiredYaw, CB.DesiredPitch, CB.bArmLocked, Step);
        Weapons(R.Bot, R.Other, CA, Step);
        Weapons(R.Other, R.Bot, CB, Step);
        const bool DeadA = R.Bot.Damage.IsMechDestroyed(), DeadB = R.Other.Damage.IsMechDestroyed();
        if (DeadA || DeadB)
        {
            R.bFinished = true;
            R.bBotWon = DeadB && !DeadA;
            break;
        }
    }
    R.Time = Time;
    R.Stats = Left.GetStats();
    return R;
}

// Share of received damage on the most-hit section. Lower is better spreading.
double Concentration(const FMech& M)
{
    double Total = 0., Peak = 0.;
    for (double D : M.Received) { Total += D; Peak = std::max(Peak, D); }
    return Total > 0. ? Peak / Total : 0.;
}

const char* SkillName(int I) { return I == 0 ? "Recruit" : I == 1 ? "Regular" : "Veteran"; }
FSkill SkillAt(int I) { return I == 0 ? FSkill::Recruit() : I == 1 ? FSkill::Regular() : FSkill::Veteran(); }

// Mount indices of the stock fit, as TimberWolf::Hardpoints orders them.
constexpr int LeftLarge = 0, RightLarge = 1, LeftMedium = 2, RightMedium = 3, Pulse = 4, LeftRack = 7, RightRack = 8;
constexpr int MediumGroup = 2, GunGroup = 4;

int LaserStarts(const FMech& M)
{
    int Sum = 0;
    for (int Mount = LeftLarge; Mount <= Pulse; ++Mount) Sum += M.Starts[static_cast<std::size_t>(Mount)];
    return Sum;
}

bool Burning(const FMech& M)
{
    for (const auto& Cycle : M.Arsenal.Cycles)
        if (Cycle.BurnLeft > 0.) return true;
    return false;
}

// Shoots a section off, and with it whatever it carries.
void Destroy(FMech& M, ERegion Section)
{
    M.Damage.ApplyInternalDamage(Section, M.Damage.GetHealth(Section).Structure);
    for (const auto Region : MechChassis::AllRegions)
        if (M.Damage.IsDisabled(Region)) M.Arsenal.LoseSection(Region);
}

// The two left-arm larges start together, then the arm is severed. Firing the surviving
// large immediately would still count as a third start inside the classic heat window.
void CheckSeveredVolleyHeat()
{
    auto Bot = Spawn({0., 0., 0.}, 0.);
    auto Target = Spawn({45000., 0., 0.}, 180.);
    auto& Arsenal = Bot.Arsenal;
    auto Fit = Arsenal.GetLoadout();
    for (int Mount = 0; Mount < static_cast<int>(MountCount); ++Mount) Fit.SetWeapon(Mount, "");
    for (const int Mount : {LeftLarge, LeftMedium, RightLarge}) Fit.SetWeapon(Mount, Armory::ERLargeLaser.Id);
    Check(Arsenal.SetLoadout(Fit), "the three-large fit is valid");
    Arsenal.Groups.Members[LeftLarge] = Arsenal.Groups.Members[LeftMedium] = 1;
    Arsenal.Groups.Members[RightLarge] = 2;
    const auto Skill = FSkill::Regular();
    FBrain Brain(Skill, 1);
    for (int Frame = 0; Frame < 260; ++Frame)
    {
        if (Frame == 120)
        {
            Arsenal.QueueGroup(1);
            Arsenal.Advance(Step, 0, Bot.Online());
            Check(Arsenal.Cycles[LeftLarge].BurnLeft > 0. && Arsenal.Cycles[LeftMedium].BurnLeft > 0.,
                "both left-arm larges are burning when the arm is severed");
            Destroy(Bot, ERegion::LeftArm);
            Arsenal.Heat = Skill.HeatCeiling * Bot.HeatSinks().Capacity - (Armory::ERLargeLaser.Heat + .1);
        }
        auto Cmd = Brain.Update(Step, Bot.Instruments(Frame * Step), Observe(Bot, Target, Step));
        Bot.Walk(Cmd.Drive, 0., Step);
        Bot.Aim(Cmd.DesiredYaw, Cmd.DesiredPitch, Cmd.bArmLocked, Step);
        if (Frame < 120) Cmd.TappedGroups = 0; // Acquire and align before the scripted volley.
        Weapons(Bot, Target, Cmd, Step);
    }
    const double BetweenStarts = Arsenal.Cycles[RightLarge].LastStart - Arsenal.Cycles[LeftLarge].LastStart;
    // Accumulating frame deltas can put an exact half-second boundary one ulp below .5.
    Check(BetweenStarts + 1.e-9 >= TimberWolf::VolleyHeatWindow, "the surviving large waits out the heat penalty");
    Check(Bot.PeakHeatFraction <= Skill.HeatCeiling, "severing a burning arm does not hide its volley heat");
}

// Left with its two machine guns: the left torso took the left arm and the pulse laser with it.
void LoseEveryLaser(FMech& M)
{
    Destroy(M, ERegion::LeftTorso);
    Destroy(M, ERegion::RightArm);
}

// Losing the last lasers in the middle of their burn. The left side is gone from the start, so
// the right arm carries the only lasers, and it is shot off 0.3 s into their first volley. A
// pilot who always twists has no laser recycle left to twist through, and its guns still work.
struct FGunsLeft
{
    bool bLostMidBurn = false;
    int RoundsAfter = 0;        // Machine-gun rounds fired once the lasers were gone.
    double DamageAfter = 0.;
    double TwistingAfter = 0.;  // Seconds.
};

FGunsLeft LoseLasersMidBurn()
{
    FSkill Skill = FSkill::Regular();
    Skill.TwistDiscipline = 1.;
    FResult R;
    R.Bot = Spawn({0., 0., 0.}, 0.);
    R.Other = Spawn({20000., 0., 0.}, 180.);
    R.Bot.Arsenal.Groups.Toggle(LeftLarge, GunGroup);
    Destroy(R.Bot, ERegion::LeftTorso);
    FBrain Brain(Skill, 1);
    FGunsLeft Out;
    int RoundsBefore = 0;
    double DamageBefore = 0.;
    for (double Time = 0.; Time < 60.; Time += Step)
    {
        const auto Cmd = BotFrame(Brain, R, EScript::Dummy, Time, Step);
        if (Out.bLostMidBurn)
        {
            Out.TwistingAfter += Cmd.bTwisting ? Step : 0.;
            continue;
        }
        const auto& Cycle = R.Bot.Arsenal.Cycles[RightLarge];
        if (Cycle.BurnLeft > 0. && R.Bot.Arsenal.Time - Cycle.LastStart >= 0.3)
        {
            Destroy(R.Bot, ERegion::RightArm);
            Out.bLostMidBurn = true;
            RoundsBefore = R.Bot.Rounds;
            DamageBefore = R.Bot.DamageDealt;
        }
    }
    Out.RoundsAfter = R.Bot.Rounds - RoundsBefore;
    Out.DamageAfter = R.Bot.DamageDealt - DamageBefore;
    return Out;
}

// A press reaches every member of a group, including one that comes ready just after the pilot
// has decided. Until the bot's first volley the reactor is held Room short of the Regular's heat
// ceiling, the Late mounts are held 4 ms from ready and the Absent ones far from it.
struct FLateStart
{
    bool bFired = false;
    int LateStarts = 0;         // Late mounts that started in the frame of that volley.
    double PeakHeatFraction = 0.;
    int Shutdowns = 0;
};

FLateStart LateStart(double Dt, double Room, std::initializer_list<int> Late, std::initializer_list<int> Absent)
{
    const FSkill Skill = FSkill::Regular();
    FResult R;
    R.Bot = Spawn({0., 0., 0.}, 0.);
    R.Other = Spawn({45000., 0., 0.}, 180.);
    FBrain Brain(Skill, 1);
    FLateStart Out;
    auto& Arsenal = R.Bot.Arsenal;
    double FiredAt = 1.e9;
    for (double Time = 0.; Time < 30. && Time < FiredAt + 3.; Time += Dt)
    {
        if (!Out.bFired)
        {
            Arsenal.Heat = Skill.HeatCeiling * R.Bot.HeatSinks().Capacity - Room;
            for (int Mount : Late) Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt = Arsenal.Time + 0.004;
            for (int Mount : Absent) Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt = Arsenal.Time + 60.;
        }
        BotFrame(Brain, R, EScript::Dummy, Time, Dt);
        if (!Out.bFired && LaserStarts(R.Bot) > 0)
        {
            Out.bFired = true;
            FiredAt = Time;
            for (int Mount : Late) Out.LateStarts += R.Bot.Starts[static_cast<std::size_t>(Mount)];
        }
    }
    Out.PeakHeatFraction = R.Bot.PeakHeatFraction;
    Out.Shutdowns = R.Bot.Shutdowns;
    return Out;
}

// What the pilot may know. The dummy's right torso is down to its last five points, which the
// bot can only learn from a completed scan. Its shots are healed so the readout never changes.
// Contact is lost for 2.5 s once the bot has fired at the weak torso, and the scan starts over.
struct FScanned
{
    int AimedUnscanned = 0;     // Frames the first scan was incomplete with the sights on the weak torso.
    int VolleysUnscanned = 0;   // Volleys before either scan completed.
    int WeakVolleysUnscanned = 0;
    int WeakVolleysScanned = 0;
    int WeakVolleysRescanned = 0;
    bool bRescanned = false;
};

FScanned ScanBeforeWeakComponent(uint64_t Seed)
{
    constexpr ERegion Weak = ERegion::RightTorso;
    FResult R;
    R.Bot = Spawn({0., 0., 0.}, 0.);
    R.Other = Spawn({65000., 0., 0.}, 180.);
    const auto& Sound = R.Other.Damage.GetHealth(Weak);
    R.Other.Damage.ApplyDamage(Weak, Sound.FrontArmor + Sound.Structure - 5.f, MechChassis::EArmorFacing::Front);
    const auto Readout = R.Other.Damage;
    FBrain Brain(FSkill::Veteran(), Seed);
    FScanned Out;
    double CoverFrom = 1.e9;
    for (double Time = 0.; Time < 90. && !(Out.bRescanned && Out.WeakVolleysRescanned); Time += Step)
    {
        const bool bCovered = Time >= CoverFrom && Time < CoverFrom + 2.5;
        const bool bFirstScan = CoverFrom > 1.e8;
        // What the pilot decides this frame rests on the scan as it stood when the frame began.
        const bool bScanned = !bCovered && R.Bot.Scan.Fraction >= 1.;
        const int Before = LaserStarts(R.Bot);
        const auto Cmd = BotFrame(Brain, R, EScript::Dummy, Time, Step, bCovered);
        R.Other.Damage = Readout;
        const bool bVolley = LaserStarts(R.Bot) > Before;
        const bool bWeak = Cmd.AimRegion == Weak;
        if (bCovered) continue;
        if (!bScanned)
        {
            Out.AimedUnscanned += bFirstScan && bWeak;
            Out.VolleysUnscanned += bVolley;
            Out.WeakVolleysUnscanned += bVolley && bWeak;
        }
        else if (bFirstScan)
        {
            Out.WeakVolleysScanned += bVolley && bWeak;
            if (bVolley && bWeak) CoverFrom = Time + Step;
        }
        else
        {
            Out.bRescanned = true;
            Out.WeakVolleysRescanned += bVolley && bWeak;
        }
    }
    return Out;
}

// When the pilot twists. From cold the first volley is the full laser alpha, and the larges
// that make the next worthwhile volley recycle four seconds after it. A pilot who always
// spreads damage twists once that burn ends, whether a frame holds several arsenal steps or
// none. The legs are kept on a straight line, so the torso's swing off the target is the twist
// alone and not the chassis turning under it. Lead starts the arsenal's 120 Hz clock that far
// ahead of the frames: at 240 Hz every other frame holds a step, so half a step of lead moves
// the press from one kind of frame to the other. This runs until the second volley.
struct FFirstTwist
{
    bool bBurned = false;
    bool bTwistedEarly = false;   // Before the first burn had ended.
    double TwistDelay = 1.e9;     // From the end of that burn to the twist, seconds.
    double Swing = 0.;            // Furthest the torso turned off the target while twisting, degrees.
    bool bFiredAgain = false;
    bool bReversedShield = false;
    int VolleysAtBurnEnd = 0;
    int FramesWithoutStep = 0;
    FStats Stats;
};

FFirstTwist FirstTwist(double Dt, double Lead, bool bTestShieldLoss = false)
{
    FSkill Skill = bTestShieldLoss ? FSkill::Elite() : FSkill::Regular();
    Skill.TwistDiscipline = 1.;
    FResult R;
    R.Bot = Spawn({0., 0., 0.}, 0.);
    R.Other = Spawn({45000., 0., 0.}, 180.);
    R.Bot.Arsenal.Advance(Lead, 0u, R.Bot.Online());
    FBrain Brain(Skill, 1);
    FFirstTwist Out;
    double BurnEnd = 1.e9;
    int FirstVolley = 0;
    float OriginalYaw = 0.f;
    for (double Time = 0.; Time < 30. && !Out.bFiredAgain; Time += Dt)
    {
        const double Clock = R.Bot.Arsenal.Time;
        const auto Cmd = Brain.Update(Dt, R.Bot.Instruments(Time), Observe(R.Bot, R.Other, Dt));
        R.Bot.Walk(Cmd.Drive, 0., Dt);
        R.Bot.Aim(Cmd.DesiredYaw, Cmd.DesiredPitch, Cmd.bArmLocked, Dt);
        RunScript(EScript::Dummy, R.Other, Time, Dt);
        Weapons(R.Bot, R.Other, Cmd, Dt);
        if (bTestShieldLoss) R.Other.Damage = MechChassis::FChassisDamageModel();
        Out.FramesWithoutStep += R.Bot.Arsenal.Time == Clock;
        const bool bEnded = BurnEnd < 1.e8;
        if (!bEnded)
        {
            Out.bTwistedEarly |= Cmd.bTwisting;
            Out.bBurned |= Burning(R.Bot);
            if (Out.bBurned && !Burning(R.Bot))
            {
                BurnEnd = Time;
                FirstVolley = LaserStarts(R.Bot);
                Out.VolleysAtBurnEnd = Brain.GetStats().Volleys;
            }
            continue;
        }
        if (Cmd.bTwisting)
        {
            Out.TwistDelay = std::min(Out.TwistDelay, Time - BurnEnd);
            const double Bearing = YawOf(R.Other.RegionCenter(ERegion::Hull) - R.Bot.Eye());
            Out.Swing = std::max(Out.Swing, std::abs(DeltaAngle(Bearing, R.Bot.LegYaw + R.Bot.TorsoYaw)));
            if (bTestShieldLoss && std::abs(Cmd.DesiredYaw) > 40.f)
            {
                if (OriginalYaw != 0.f)
                {
                    Out.bReversedShield = Cmd.DesiredYaw * OriginalYaw < 0.f;
                    break;
                }
                OriginalYaw = Cmd.DesiredYaw;
                const auto Side = OriginalYaw > 0.f ? ERegion::LeftTorso : ERegion::RightTorso;
                const auto Health = R.Bot.Damage.GetHealth(Side);
                R.Bot.Damage.ApplyDamage(Side, Health.FrontArmor + Health.Structure, MechChassis::EArmorFacing::Front);
                Check(R.Bot.Damage.IsDisabled(Side), "the test destroys the torso exposed mid-twist");
            }
        }
        Out.bFiredAgain = LaserStarts(R.Bot) > FirstVolley;
    }
    Out.Stats = Brain.GetStats();
    return Out;
}
}

int main()
{
    {
        FBrain Brain;
        FSelf Self;
        Self.Weapons.fill(-1);
        Check(Brain.Update(0., Self, {}).bArmLocked, "an unarmed bot keeps its arms locked");
        Self.Weapons[0] = 0;
        Self.MountRegions[0] = ERegion::LeftArm;
        Self.Weapons[1] = 0;
        Self.MountRegions[1] = ERegion::RightArm;
        Check(!Brain.Update(0., Self, {}).bArmLocked, "an arm-only bot can aim its arms independently");
        Self.Weapons[2] = 0;
        Self.MountRegions[2] = ERegion::LeftTorso;
        Self.ReadyIn[2] = 1.e9;
        Check(Brain.Update(0., Self, {}).bArmLocked, "a fitted torso weapon requires arm lock even while offline");
        Self.Weapons[0] = Self.Weapons[1] = -1;
        Check(Brain.Update(0., Self, {}).bArmLocked, "a torso-only bot keeps its arms locked");
    }
    for (const auto& [distance, seconds] : std::array<std::pair<double, double>,6>{{
        {0.,2.}, {29999.9,2.}, {30000.,4.5}, {49999.9,4.5}, {50000.,7.}, {80000.,7.}}})
    {
        RangeSensors::FTargetScan scan;
        RangeSensors::FTargetScan pending;
        pending.AdvanceUnconfirmed(.15, distance);
        Check(std::abs(pending.Fraction - .15 / seconds) < 1.e-9 && pending.ContactLevel == 2,
            "a newly selected return shows scan progress during the first server round trip");
        pending.AdvanceUnconfirmed(seconds, distance);
        Check(pending.Fraction < 1. && pending.ContactLevel == 2 && !pending.HasReadout(true) && pending.Elapsed == 0.,
            "unconfirmed progress cannot identify armor or enter scan memory");
        scan.Advance(seconds-.01, distance, true);
        Check(!scan.HasReadout(true), "target details stay hidden until the last scan tick");
        scan.Advance(.01, distance, true);
        Check(scan.HasReadout(true) && scan.IntroFraction() < .001f, "details unlock at the October range threshold");
        scan.Advance(4./30., distance, true);
        Check(scan.IntroFraction() == 1.f, "the four-frame panel entrance completes");
        scan.Advance(.25, distance, false);
        Check(!scan.HasReadout(false) && scan.IntroFraction()==0.f, "cover hides the detailed readout immediately");
        scan.Advance(.24, distance, true);
        Check(!scan.HasReadout(true), "short cover consumes the elapsed scan time");
        scan.Advance(.01, distance, true);
        Check(scan.HasReadout(true), "regaining the lost time restores the readout");
    }
    {
        RangeSensors::FTargetScan card;
        card.Advance(1.99, 50000., true);
        Check(card.ContactLevel == 2, "the initial range box withholds identity");
        card.Advance(.01, 50000., true);
        Check(card.ContactLevel == 3, "identity appears at two seconds within 600 m");
        card.Advance(2., 50000., true);
        Check(card.ContactLevel == 4 && !card.HasReadout(true), "integrity precedes the full 500 m readout");
        RangeSensors::FTargetScan distant;
        distant.Advance(5., 60001., true);
        Check(distant.ContactLevel == 2, "the distant range box withholds identity until its scan completes");
    }
    {
        RangeSensors::FTargetScan scan;
        const auto Advance = [&](double Seconds, bool Visible)
        {
            scan.Advance(Seconds, 40000., Visible, RangeSensors::DirectRangeCm, RangeSensors::PilotScanGraceSeconds);
        };
        Advance(4.4, true);
        Advance(.15, false);
        Check(scan.Fraction == 0. && scan.Elapsed == 4.4, "a brief loss pauses a partial pilot scan");
        Advance(.1, true);
        Advance(.2, true);
        Advance(.2, false);
        Check(!scan.HasReadout(false) && scan.IntroFraction() == 0.f, "cover immediately hides a completed pilot scan");
        Advance(.01, true);
        Check(scan.HasReadout(true) && scan.IntroFraction() == 1.f, "short cover preserves the open pilot readout on return");
        Advance(.5, false);
        Advance(.1, true);
        Check(!scan.HasReadout(true), "a sustained loss still drains pilot scan time");
    }
    {
        RangeSensors::FTargetScan scan;
        scan.Advance(1., 60000., true);
        scan.Advance(1., 25000., true);
        Check(scan.HasReadout(true), "crossing a range band preserves elapsed seconds");
        scan.Advance(.2, 25000., true);
        scan.Advance(.01, 30100., true);
        Check(scan.HasReadout(true) && scan.IntroFraction() == 1.f, "a continuously visible identified mech keeps its card past 300 m");
        scan.Advance(.01, 50100., true);
        Check(scan.HasReadout(true) && scan.IntroFraction() == 1.f, "an identified mech crossing 500 m keeps its card and entrance state");
        scan.Advance(.25, 50100., false);
        Check(!scan.HasReadout(false), "a completed long-range contact disappears in full cover");
        scan.Advance(.24, 50100., true);
        Check(!scan.HasReadout(true), "cover still drains observation time after a band crossing");
        scan.Advance(.01, 50100., true);
        Check(scan.HasReadout(true), "regaining the lost observation time restores that contact");
        scan.Advance(10., 25000., false);
        scan.Advance(.1, 25000., true);
        Check(scan.Fraction < .06, "prolonged loss clears all earned scan time");
    }

    // Data-derived band: the stock fit keeps 85% of its laser DPS out to about 450 m.
    {
        FMech M;
        const double Preferred = PreferredRange(M.Instruments(0.));
        std::printf("Preferred laser range: %.0f m\n", Preferred);
        Check(Preferred >= 420. && Preferred <= 480., "stock preferred range near 450 m");
        auto ArmsOff = M.Instruments(0.);
        ArmsOff.ReadyIn[0] = ArmsOff.ReadyIn[1] = ArmsOff.ReadyIn[2] = ArmsOff.ReadyIn[3] = 1.e9;
        Check(PreferredRange(ArmsOff) < Preferred, "losing both arms shortens the preferred range");
        auto NoLasers = M.Instruments(0.);
        for (std::size_t I = 0; I < NoLasers.Weapons.size(); ++I)
            if (const auto* Spec = SpecAt(NoLasers.Weapons, I); Spec && Spec->Category == TimberWolf::EHardpointType::Energy)
                NoLasers.ReadyIn[I] = 1.e9;
        const double Ballistic = PreferredRange(NoLasers);
        Check(Ballistic > 50. && Ballistic < Preferred, "a fit without lasers falls back to its machine-gun band");
    }

    // Gunnery against the range dummies.
    for (int S = 0; S < 3; ++S)
    {
        for (EScript Script : {EScript::Dummy, EScript::Strafer})
        {
            double TimeSum = 0., Accuracy = 0., PeakHeat = 0.;
            int Kills = 0, Shutdowns = 0;
            constexpr int Runs = 12;
            for (int Seed = 1; Seed <= Runs; ++Seed)
            {
                const auto R = VersusScript(Script, SkillAt(S), static_cast<uint64_t>(Seed), 450., 240.);
                Kills += R.bBotWon;
                TimeSum += R.Time;
                Accuracy += R.Bot.DamagePotential > 0. ? R.Bot.DamageDealt / R.Bot.DamagePotential : 0.;
                PeakHeat = std::max(PeakHeat, R.Bot.PeakHeatFraction);
                Shutdowns += R.Bot.Shutdowns;
            }
            std::printf("%-7s vs %-7s: %2d/%d kills, mean %.1f s, accuracy %.0f%%, peak heat %.0f%%, shutdowns %d\n",
                SkillName(S), Script == EScript::Dummy ? "dummy" : "strafer", Kills, Runs, TimeSum / Runs,
                100. * Accuracy / Runs, 100. * PeakHeat, Shutdowns);
            Check(Kills == Runs, "every bot kills a range dummy or strafer inside four minutes");
            Check(Shutdowns == 0, "the heat governor never shuts the reactor down");
            Check(PeakHeat < 1., "heat stays under capacity");
            Check(PeakHeat <= SkillAt(S).HeatCeiling, "no volley takes the reactor past the pilot's heat ceiling");
            if (S == 2 && Script == EScript::Dummy) Check(TimeSum / Runs < 75., "a veteran kills the dummy inside 75 s");
        }
    }

    // Range keeping and twisting in a mirror match.
    {
        double EngageTime = 0., EngageRange = 0., Concentrated = 0.;
        int Volleys = 0, Twists = 0, Finished = 0, LeftWins = 0;
        constexpr int Runs = 20;
        for (int Seed = 1; Seed <= Runs; ++Seed)
        {
            const auto R = Duel(FSkill::Regular(), FSkill::Regular(), static_cast<uint64_t>(Seed), 300.);
            EngageTime += R.Stats.EngageTime;
            EngageRange += R.Stats.EngageRangeSum;
            Volleys += R.Stats.Volleys;
            Twists += R.Stats.Twists;
            Finished += R.bFinished;
            LeftWins += R.bBotWon;
            Concentrated += Concentration(R.Bot);
        }
        const double MeanRange = EngageTime > 0. ? EngageRange / EngageTime : 0.;
        std::printf("Regular mirror: %d/%d finished, side A won %d, mean engage range %.0f m, %d volleys, %d twists, "
            "top section %.0f%% of damage taken\n", Finished, Runs, LeftWins, MeanRange, Volleys, Twists, 100. * Concentrated / Runs);
        Check(Finished >= Runs * 8 / 10, "most mirror matches end inside five minutes");
        Check(LeftWins >= Runs / 5 && LeftWins <= Runs * 4 / 5, "a mirror match is not one-sided");
        Check(MeanRange > 330. && MeanRange < 560., "regulars fight near the 450 m band");
        Check(Twists * 2 >= Volleys, "regulars spread damage after at least half their volleys");
    }

    // A slow frame spans four arsenal steps, so a mount can come ready inside the frame that fires
    // its group. In these fights that happens to a volley with no heat to spare for it.
    for (int S = 0; S < 3; ++S)
    {
        for (EScript Script : {EScript::Dummy, EScript::Strafer})
        {
            for (uint64_t Seed : {uint64_t{23}, uint64_t{29}})
            {
                const auto R = VersusScript(Script, SkillAt(S), Seed, 450., 240., 1. / 30.);
                std::printf("%-7s vs %-7s at 30 Hz, seed %d: %s in %.1f s, peak heat %.0f%%, shutdowns %d\n", SkillName(S),
                    Script == EScript::Dummy ? "dummy" : "strafer", static_cast<int>(Seed), R.bBotWon ? "kill" : "no kill",
                    R.Time, 100. * R.Bot.PeakHeatFraction, R.Bot.Shutdowns);
                Check(R.bBotWon, "the bot still wins at 30 Hz");
                Check(R.Bot.Shutdowns == 0, "a slow frame does not shut the reactor down");
                Check(R.Bot.PeakHeatFraction <= SkillAt(S).HeatCeiling, "a slow frame does not take heat past the ceiling");
            }
        }
    }

    // The same press, one decision at a time. First the larges come ready 4 ms after a volley of
    // the mediums and the pulse, with room for those three only. Then one medium comes ready 4 ms
    // after the other, with room for one, and nothing else to fire.
    for (double Hz : {30., 60., 240.})
    {
        const auto Group = LateStart(1. / Hz, 15., {LeftLarge, RightLarge}, {});
        const auto Member = LateStart(1. / Hz, 8.5, {RightMedium}, {LeftLarge, RightLarge, Pulse});
        std::printf("Late starts at %3.0f Hz: other group %d, peak heat %.0f%%; same group %d, peak heat %.0f%%\n", Hz,
            Group.LateStarts, 100. * Group.PeakHeatFraction, Member.LateStarts, 100. * Member.PeakHeatFraction);
        Check(Group.bFired && Member.bFired, "the bot fires the volley that fits");
        Check(Group.LateStarts == 0, "a group that comes ready after the decision does not start");
        Check(Member.LateStarts == 0, "a mount that comes ready after the rest of its group does not start");
        Check(Group.Shutdowns + Member.Shutdowns == 0, "a late mount does not shut the reactor down");
        Check(std::max(Group.PeakHeatFraction, Member.PeakHeatFraction) <= FSkill::Regular().HeatCeiling,
            "a late mount does not take heat past the ceiling");
    }

    CheckSeveredVolleyHeat();

    // A group with a loaded launcher would fire missiles with its direct-fire weapons.
    {
        const auto WithLasers = VersusScript(EScript::Dummy, FSkill::Regular(), 1u, 450., 240., Step,
            [](FMech& Bot) { Bot.Arsenal.Groups.Toggle(LeftRack, MediumGroup); });
        std::printf("Rack grouped with the mediums: %s in %.1f s, %d missiles, %d medium burns\n",
            WithLasers.bBotWon ? "kill" : "no kill", WithLasers.Time, WithLasers.Bot.Missiles,
            WithLasers.Bot.Starts[LeftMedium] + WithLasers.Bot.Starts[RightMedium]);
        Check(WithLasers.Bot.Missiles == 0 && WithLasers.Bot.Starts[LeftRack] == 0, "a laser volley never launches a rack");
        Check(WithLasers.bBotWon, "the bot still wins with its other laser groups");
        Check(WithLasers.Bot.PeakHeatFraction <= FSkill::Regular().HeatCeiling, "a grouped rack does not add unbudgeted heat");

        const auto WithGuns = VersusScript(EScript::Dummy, FSkill::Regular(), 1u, 200., 60., Step, [](FMech& Bot)
        {
            LoseEveryLaser(Bot);
            Bot.Arsenal.Groups.Toggle(RightRack, GunGroup);
        });
        Check(WithGuns.Bot.Missiles == 0 && WithGuns.Bot.Starts[RightRack] == 0, "holding the machine guns never launches a rack");

        // Once the bins are dry the launcher is dead weight and the group is the lasers' again.
        const auto Dry = VersusScript(EScript::Dummy, FSkill::Regular(), 1u, 450., 240., Step, [](FMech& Bot)
        {
            Bot.Arsenal.Groups.Toggle(LeftRack, MediumGroup);
            Bot.Arsenal.LRMRounds = {};
        });
        Check(Dry.Bot.Starts[LeftMedium] + Dry.Bot.Starts[RightMedium] > 0, "an empty rack does not lock up its group");
    }

    // A working machine gun must not wait on a destroyed laser that shares its group.
    {
        const auto R = VersusScript(EScript::Dummy, FSkill::Regular(), 1u, 200., 60., Step, [](FMech& Bot)
        {
            Bot.Arsenal.Groups.Toggle(LeftLarge, GunGroup);
            LoseEveryLaser(Bot);
        });
        std::printf("Machine guns grouped with a destroyed laser: %d rounds, %.1f damage in %.0f s\n", R.Bot.Rounds,
            R.Bot.DamageDealt, R.Time);
        Check(LaserStarts(R.Bot) == 0, "a destroyed laser does not fire");
        Check(R.Bot.Rounds > 0 && R.Bot.DamageDealt > 0., "machine guns fire from a group they share with a destroyed laser");

        const auto Left = LoseLasersMidBurn();
        std::printf("Last lasers shot off mid-burn: %d rounds and %.1f damage afterwards, twisting for %.1f s\n",
            Left.RoundsAfter, Left.DamageAfter, Left.TwistingAfter);
        Check(Left.bLostMidBurn, "the last lasers are lost during their burn");
        Check(Left.TwistingAfter < 1., "a bot with no laser left does not twist to wait for one");
        Check(Left.RoundsAfter > 0 && Left.DamageAfter > 0., "machine guns fire once the last laser is lost mid-burn");
    }

    // The armor readout takes a completed scan, and a new one after contact is lost.
    {
        const auto Scan = ScanBeforeWeakComponent(1u);
        std::printf("Weak torso: %d volleys before a scan completed, %d of them at it; %d at it after the first scan, "
            "%d after the second\n", Scan.VolleysUnscanned, Scan.WeakVolleysUnscanned, Scan.WeakVolleysScanned,
            Scan.WeakVolleysRescanned);
        Check(Scan.AimedUnscanned == 0, "the bot does not aim for damage it has not scanned");
        Check(Scan.VolleysUnscanned > 0, "the bot fires while its scan is running");
        Check(Scan.WeakVolleysUnscanned == 0, "no volley goes at the weak torso before a scan completes");
        Check(Scan.WeakVolleysScanned > 0, "a completed scan sends volleys at the weak torso");
        Check(Scan.bRescanned && Scan.WeakVolleysRescanned > 0, "a new scan after lost contact finds the weak torso again");
    }

    // Twisting follows the burn itself at every frame rate. Above 120 Hz some frames hold no
    // arsenal step, so a press and the beams it starts can be frames apart.
    for (double Hz : {30., 60., 144., 240., 1000.})
    {
        for (double Lead : {0., .5 / 120.})
        {
            const auto T = FirstTwist(1. / Hz, Lead);
            std::printf("First twist at %4.0f Hz, arsenal %.1f ms ahead: %.3f s after the burn, %.0f degrees off the target, "
                "%d frames without an arsenal step\n", Hz, 1000. * Lead, T.TwistDelay, T.Swing, T.FramesWithoutStep);
            Check(T.bBurned && T.VolleysAtBurnEnd == 1, "one press is one volley");
            Check(!T.bTwistedEarly, "the bot does not twist before its beams have burned");
            Check(T.TwistDelay <= 0.1, "the bot twists as soon as the burn ends");
            Check(T.Swing > 55. && T.Swing < 75., "the twist turns the torso about 65 degrees off the target");
            Check(T.bFiredAgain && T.Stats.Twists == 1, "the bot turns back for its next volley");
            if (Hz > 120.) Check(T.FramesWithoutStep > 0, "frames above 120 Hz can pass without an arsenal step");
        }
    }
    Check(FirstTwist(Step, 0., true).bReversedShield, "the bot reverses an active twist after its shield torso is destroyed");

    // Skill ordering: better pilots win more often.
    for (auto Pair : {std::array<int, 2>{2, 0}, std::array<int, 2>{2, 1}, std::array<int, 2>{1, 0}})
    {
        int Wins = 0, Losses = 0;
        constexpr int Runs = 30;
        for (int Seed = 1; Seed <= Runs; ++Seed)
        {
            const auto R = Duel(SkillAt(Pair[0]), SkillAt(Pair[1]), static_cast<uint64_t>(100 + Seed), 300.);
            if (R.bFinished) (R.bBotWon ? Wins : Losses) += 1;
        }
        std::printf("%s vs %s: %d-%d\n", SkillName(Pair[0]), SkillName(Pair[1]), Wins, Losses);
        Check(Wins > Losses, "the stronger skill profile wins more duels");
    }

    // Determinism: same seed, same fight.
    {
        const auto A = Duel(FSkill::Regular(), FSkill::Veteran(), 42u, 120.);
        const auto B = Duel(FSkill::Regular(), FSkill::Veteran(), 42u, 120.);
        Check(A.Time == B.Time && A.Bot.DamageDealt == B.Bot.DamageDealt, "a seeded duel replays exactly");
    }

    std::printf("%s: bot brain, %d failures\n", Failures ? "FAIL" : "PASS", Failures);
    return Failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
