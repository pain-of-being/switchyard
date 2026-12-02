#pragma once

namespace MechChassis
{
// Preserve published engine identifiers. Value 1 was used by legacy IS XL fits.
enum class EEngineType { Standard = 0, ClanXL = 2, XLR = 3 };

constexpr bool HasSideMountedEngine(EEngineType Type) { return Type != EEngineType::Standard; }
}
