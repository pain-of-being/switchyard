#include "RangePilotCloudSmoke.h"
#include "RangeMechInventory.h"
#include "RangePilotProfile.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#if !UE_BUILD_SHIPPING
namespace
{
bool HasCloudRefit(const RangeMechInventory::FInventory& Bays)
{
    const int32 FactoryCount = RangeMechInventory::Catalog().Num();
    const auto* Bay = Bays.Find(FactoryCount + 1);
    const auto* Original = Bays.Find(1);
    return Bays.Owned.Num() == FactoryCount + 1 && Bays.ActiveId == FactoryCount + 1 &&
        Bay && Bay->ChassisId == TEXT("TimberWolf") && !Bay->Fit.WeaponAt(0) &&
        Bay->Fit.WeaponCount() == Armory::TimberWolfStock.WeaponCount() - 1 &&
        Original && Armory::SameId(Original->Fit.ItemIdAt(0), Armory::ERLargeLaser.Id);
}

struct FPilotCloudSmoke
{
    enum class EStep { Start, SignIn, Save };
    bool bWrite;
    EStep Step = EStep::Start;
    double Start = FPlatformTime::Seconds();
    bool bRetried = false;

    bool Finish(const TCHAR* Failure = nullptr) const
    {
        const TCHAR* Mode = bWrite ? TEXT("WRITE") : TEXT("READ");
        if (Failure)
        {
            UE_LOG(LogTemp, Error, TEXT("Pilot cloud %s FAILED | %s | %s"), Mode, Failure, *RangePilotProfile::Message());
        }
        else
        {
            UE_LOG(LogTemp, Display, TEXT("Pilot cloud %s PASSED"), Mode);
        }
        FPlatformMisc::RequestExitWithStatus(false, Failure ? 1 : 0);
        return false;
    }

    bool Tick(float)
    {
        namespace Profile = RangePilotProfile;
        namespace Bays = RangeMechInventory;
        if (FPlatformTime::Seconds() - Start > 100.) return Finish(TEXT("Cloud request timed out"));
        if (Step == EStep::Start)
        {
            const auto Guest = Bays::Load();
            if (Guest.ActiveId != 1 || Guest.Owned.Num() != Bays::Catalog().Num())
                return Finish(TEXT("Use a fresh guest user directory"));
            const FString Email = FPlatformMisc::GetEnvironmentVariable(TEXT("SWITCHYARD_QA_EMAIL"));
            FString Secret = FPlatformMisc::GetEnvironmentVariable(TEXT("SWITCHYARD_QA_PASSWORD"));
            if (Email.IsEmpty() || Secret.IsEmpty()) return Finish(TEXT("Missing child-process fixture credentials"));
            FPlatformMisc::SetEnvironmentVar(TEXT("SWITCHYARD_QA_EMAIL"), TEXT(""));
            FPlatformMisc::SetEnvironmentVar(TEXT("SWITCHYARD_QA_PASSWORD"), TEXT(""));
            Step = EStep::SignIn;
            Profile::SignIn(Email, Secret, FSimpleDelegate());
            FMemory::Memzero(Secret.GetCharArray().GetData(), Secret.GetCharArray().Num() * sizeof(TCHAR));
            return true;
        }
        if (Step == EStep::SignIn)
        {
            if (Profile::Phase() == Profile::EPhase::Working) return true;
            if (Profile::Phase() != Profile::EPhase::SignedIn) return Finish(TEXT("Sign-in or bay download failed"));
            const auto Remote = Bays::Load();
            if (bWrite && !HasCloudRefit(Remote))
            {
                const int32 FactoryCount = Bays::Catalog().Num();
                if (Remote.Owned.Num() != FactoryCount || Remote.ActiveId != 1)
                    return Finish(TEXT("Fixture requires a fresh pilot account"));
                const int32 Id = Bays::AddStockCopy(TEXT("TimberWolf"));
                auto Fit = Armory::TimberWolfStock;
                if (Id != FactoryCount + 1 || !Fit.SetWeapon(0, nullptr) || !Bays::EquipFit(Id, Fit))
                    return Finish(TEXT("Could not add and equip the independent refit"));
            }
            if (!HasCloudRefit(Bays::Load())) return Finish(TEXT("Cloud bay, active choice or refit did not match"));
            Step = EStep::Save;
        }
        if (Profile::IsSaving()) return true;
        if (Profile::HasUnsavedChanges())
        {
            if (bRetried) return Finish(TEXT("Cloud did not acknowledge the updated bays"));
            bRetried = true;
            Profile::RetrySave();
            return true;
        }
        Profile::SignOut(FSimpleDelegate());
        const auto Guest = Bays::Load();
        if (Profile::Phase() != Profile::EPhase::Guest || Guest.ActiveId != 1 || Guest.Owned.Num() != Bays::Catalog().Num())
            return Finish(TEXT("Sign-out did not restore the separate local guest"));
        return Finish();
    }
};
}
#endif

bool StartPilotCloudSmokeFromCommandLine()
{
#if !UE_BUILD_SHIPPING
    const bool bWrite = FParse::Param(FCommandLine::Get(), TEXT("RangePilotCloudWrite"));
    if (bWrite || FParse::Param(FCommandLine::Get(), TEXT("RangePilotCloudRead")))
    {
        const auto Check = MakeShared<FPilotCloudSmoke>();
        Check->bWrite = bWrite;
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Check](float Delta) { return Check->Tick(Delta); }), .1f);
        return true;
    }
#endif
    return false;
}
