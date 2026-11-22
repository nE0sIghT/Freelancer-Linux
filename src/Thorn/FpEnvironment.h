#pragma once
#include "../include/portable_fp_environment.h"
namespace ThornFpEnvironment
{
    inline unsigned Precision() { return PortableFpEnvironment::Precision(); }
    inline int Rounding() { return PortableFpEnvironment::Rounding(); }
}
