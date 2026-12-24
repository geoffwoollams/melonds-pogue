/* melonds-pogue. Copyright (C) 2026 Geoff Woollams. GPL-3.0-or-later (LICENSE), with the attribution in NOTICE. */
/* What the core asks of a DSi. The console here is always a DS (ConsoleType is 0), so none of it is reached: there is no way to make one. */
#pragma once
#include "NDS.h"

namespace melonDS
{
struct DSiSound
{
    template <typename Output> void SampleClock(Output&&) {}
};

class DSi final : public NDS
{
public:
    DSi() = delete;
    void SoftReset() {}
    void RunNDMAs(u32) {}
    void StallNDMAs() {}
    void CheckNDMAs(u32, u32) {}

    std::array<u8, DSiBIOSSize> ARM9iBIOS, ARM7iBIOS;
    u16 SCFG_BIOS;
    u8* NWRAMMap_A[2][4];
    u8* NWRAMMap_B[3][8];
    u8* NWRAMMap_C[3][8];
    u32 NWRAMStart[2][3], NWRAMEnd[2][3], NWRAMMask[2][3];
    DSiSound I2S;
};
}
