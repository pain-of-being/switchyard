#pragma once

class ARangeWalker;

namespace RangePauseScene
{
    // The effect is applied to the range world before Canvas and Slate render.
    void SetEnabled(ARangeWalker& Pilot, bool bEnabled);
}
