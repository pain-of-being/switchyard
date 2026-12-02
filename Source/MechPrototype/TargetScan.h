#pragma once

#include <algorithm>

namespace RangeSensors
{
constexpr double DirectRangeCm = 80000.;
constexpr double UavRangeCm = 24000.;
constexpr float UavSeconds = 60.f;
constexpr double PilotScanGraceSeconds = .25;
// A pilot keeps tracking a selected 'Mech, with its paper doll, for five seconds after its last sensor return. That
// was timed in the live client on 2026-11-27 by looking away from a targeted 'Mech. It matches a trained pilot: the
// client's five Target Decay nodes add 0.7 s each (3.5 s) to a base that players report as about 1.5 s. Every pilot
// here flies with trained handling, so every pilot gets the trained decay. The missile seeker keeps its own two seconds.
constexpr double TargetDecaySeconds = 5.;

// The October client measures horizontal distance between the two actors.
constexpr double ScanSeconds(double DistanceCm)
{
    return DistanceCm < 30000. ? 2. : DistanceCm < 50000. ? 4.5 : 7.;
}

struct FTargetScan
{
    double Elapsed = 0.;
    double Fraction = 0.;
    double ReadoutAge = 0.;
    double StageAge = 0.;
    double LostSeconds = 0.;
    int ContactLevel = 1;
    bool bIdentified = false;

    // Before the host confirms a newly selected return, only its acquisition bar and range are available.
    void AdvanceUnconfirmed(double Seconds, double DistanceCm)
    {
        Fraction = std::min(.99, Fraction + Seconds / ScanSeconds(DistanceCm));
        ContactLevel = 2;
    }

    void Advance(double Seconds, double DistanceCm, bool bVisible, double ReachCm = DirectRangeCm,
        double GraceSeconds = 0.)
    {
        const double Duration = ScanSeconds(DistanceCm);
        const double Previous = Elapsed;
        if (!bVisible)
        {
            // A very brief missed return pauses the pilot's scan. Live data still disappears immediately.
            const double Paused = std::min(Seconds, std::max(0., GraceSeconds - LostSeconds));
            const double Decay = Seconds - Paused;
            LostSeconds += Paused;
            Elapsed = std::max(0., Elapsed - Decay);
            if (GraceSeconds <= 0. || Decay > 1e-9)
            {
                bIdentified = false;
                ReadoutAge = 0.;
            }
            Fraction = StageAge = 0.;
            ContactLevel = 1;
            return;
        }
        LostSeconds = 0.;
        // Keep an identified contact while it remains visible, even as it walks into a slower scan band.
        const bool AlreadyIdentified = bIdentified;
        Elapsed = AlreadyIdentified ? Duration : std::min(Duration, Elapsed + Seconds);
        const bool Ready = Elapsed + 1e-9 >= Duration;
        bIdentified = Ready;
        Fraction = Ready ? 1. : Elapsed / Duration;
        const double TimeToIdentify = AlreadyIdentified ? 0. : std::max(0., Duration - Previous);
        ReadoutAge = Ready ? ReadoutAge + std::max(0., Seconds - TimeToIdentify) : 0.;
        if (Ready)
        {
            ContactLevel = 5;
            StageAge = 0.;
            return;
        }
        // Markers gain a range box immediately. Identity and integrity each need two more seconds
        // inside their own share of sensor reach. A complete active scan reveals all fields.
        if (ContactLevel < 2 || ContactLevel == 5) ContactLevel = 2;
        const int ReachLevel = DistanceCm <= ReachCm * .625 ? 4 : DistanceCm <= ReachCm * .75 ? 3 : 2;
        if (ContactLevel == ReachLevel) { StageAge = 0.; return; }
        StageAge += Seconds;
        while (StageAge + 1e-9 >= 2. && ContactLevel != ReachLevel)
        {
            ContactLevel += ContactLevel < ReachLevel ? 1 : -1;
            StageAge = std::max(0., StageAge - 2.);
        }
    }

    bool HasReadout(bool bVisible) const { return bVisible && Fraction >= 1.; }
    float IntroFraction() const { return Fraction >= 1. ? static_cast<float>(std::min(1., ReadoutAge * 30. / 4.)) : 0.f; }
};
}
