/* melonds-pogue. Copyright (C) 2026 Geoff Woollams. GPL-3.0-or-later (LICENSE), with the attribution in NOTICE. */
#pragma once
#include "SPI.h"
namespace melonDS
{
class DSi;
// (NDS is the DS's own touch screen's: SPI.cpp only makes this one for a DSi)
class DSi_TSC : public TSC
{
public:
    DSi_TSC(melonDS::NDS& nds) : TSC(nds) {}
};
}
