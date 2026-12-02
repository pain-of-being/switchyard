#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Controller.h"
#include "MechBotBrain.h"
#include "RangeBotController.generated.h"

// Flies one ARangeWalker against the player with MechBot::FBrain. The brain reads the
// walker's instruments and the player's sensor picture, and drives it only through
// ARangeWalker::ApplyBotCommand: the same throttle, steering, aim and trigger paths a
// pilot uses. Enabled with -RangeBot; gunnery is Elite at every tactical skill.
UCLASS()
class ARangeBotController : public AController
{
    GENERATED_BODY()

public:
    ARangeBotController();
    virtual void Tick(float DeltaSeconds) override;
    virtual void OnPossess(APawn* InPawn) override;

    void SetSkill(const MechBot::FSkill& Skill, uint64 Seed);
    void ResetBrain();
    const MechBot::FCommand& GetLastCommand() const { return LastCommand; }

    static MechBot::FSkill SkillFromCommandLine(FString* OutName = nullptr);

private:
    MechBot::FBrain Brain;
    MechBot::FCommand LastCommand;
    bool bLog = false;
    bool bHoldingForColdStart = false;
    double NextLog = 0.;
};
