#pragma once

#include "RangeWalker.h"
#include "RangeCataphractTarget.generated.h"

class ARangeArena;

UCLASS()
class ARangeCataphractTarget final : public ARangeWalker
{
    GENERATED_BODY()

public:
    static ARangeCataphractTarget* SpawnInCanyon(ARangeArena& Arena, bool bAtlas = false);
    const TCHAR* GetChassisLabel() const override;
    bool IsAtlasStudy() const { return bAtlasStudy; }
    const TCHAR* GetScanWeapon(int32 Index, bool& bOnline) const override;
    double GetCourseTime() const { return CourseTime; }

private:
    void AdvanceRangeTarget(float DeltaSeconds) override;
    void InstallStudyMesh(USkeletalMesh& Skin, URangeNativeHitModel& Hull, double HalfHeight);
    bool bAtlasStudy = false;
    double CourseTime = 0.;
    double LaneYaw = 0.;
};
