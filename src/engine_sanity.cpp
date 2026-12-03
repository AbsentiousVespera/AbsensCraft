#include "engine_sanity.h"

#include <algorithm>
#include <cmath>

namespace absenscraft::sanity
{
double Clamp(double value)
{
    if(std::isnan(value)) return value;
    return std::clamp(value,0.0,Maximum);
}

Stage GetStage(double value)
{
    value=Clamp(value);
    if(value>60.0) return Stage::Steady;
    if(value>40.0) return Stage::Uneasy;
    return value>20.0?Stage::Frayed:Stage::Broken;
}

double DeltaPerSecond(Environment environment)
{
    if(!environment.inRealm) return OutsideRecoveryPerSecond;
    if(environment.blockLight>=SafeLight) return LightRecoveryPerSecond;
    double drain=environment.drainPerMinute/60.0;
    if(environment.blockLight<=DarkLight) drain+=DarknessDrainPerSecond;
    return -drain;
}

double Step(double current,Environment environment,int seconds)
{
    return Clamp(current+DeltaPerSecond(environment)*seconds);
}

double Lose(double current,double amount)
{
    return Clamp(current-(std::isnan(amount)?amount:std::max(0.0,amount)));
}

double Restore(double current,double amount)
{
    return Clamp(current+(std::isnan(amount)?amount:std::max(0.0,amount)));
}
}
