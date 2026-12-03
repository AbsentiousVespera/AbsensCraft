#include "engine_runtime.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace absenscraft
{
EngineRuntime::EngineRuntime(double fixedStepSeconds,size_t maxStepsPerAdvance)
    : fixedStepSeconds_(fixedStepSeconds),maxStepsPerAdvance_(maxStepsPerAdvance)
{
    if(!std::isfinite(fixedStepSeconds_)||fixedStepSeconds_<=0.0)
        throw std::invalid_argument("Engine fixed step must be a finite positive duration.");
    if(maxStepsPerAdvance_==0)
        throw std::invalid_argument("Engine runtime must allow at least one fixed step per advance.");
}

EngineRuntime::~EngineRuntime()
{
    Stop();
}

bool EngineRuntime::Start()
{
    if(running_) return false;
    accumulator_=0.0;
    running_=true;
    activeSystemCount_=0;
    try
    {
        for(auto& system:systems_)
        {
            system->OnStart(scene_);
            ++activeSystemCount_;
        }
    }
    catch(...)
    {
        while(activeSystemCount_>0) systems_[--activeSystemCount_]->OnStop(scene_);
        running_=false;
        throw;
    }
    return true;
}

void EngineRuntime::Stop()
{
    while(activeSystemCount_>0) systems_[--activeSystemCount_]->OnStop(scene_);
    running_=false;
    accumulator_=0.0;
}

bool EngineRuntime::AddSystem(std::unique_ptr<EngineSystem> system)
{
    if(running_||!system) return false;
    systems_.push_back(std::move(system));
    return true;
}

size_t EngineRuntime::Advance(double elapsedSeconds)
{
    return Advance(elapsedSeconds,{});
}

size_t EngineRuntime::Advance(double elapsedSeconds,const FixedUpdate& update)
{
    if(!running_||(!update&&activeSystemCount_==0)||!std::isfinite(elapsedSeconds)||elapsedSeconds<=0.0) return 0;
    const double maxFrameDelta=std::max(0.25,fixedStepSeconds_*static_cast<double>(maxStepsPerAdvance_));
    accumulator_+=elapsedSeconds>maxFrameDelta?maxFrameDelta:elapsedSeconds;
    size_t steps=0;
    while(running_&&accumulator_>=fixedStepSeconds_&&steps<maxStepsPerAdvance_)
    {
        for(size_t i=0;i<activeSystemCount_&&running_;++i)
            systems_[i]->FixedUpdate(scene_,fixedStepSeconds_);
        if(running_&&update) update(scene_,fixedStepSeconds_);
        ++steps;
        ++tickCount_;
        if(!running_) break;
        accumulator_-=fixedStepSeconds_;
    }
    if(accumulator_>=fixedStepSeconds_)
    {
        accumulator_=std::fmod(accumulator_,fixedStepSeconds_);
        ++droppedBacklogCount_;
    }
    return steps;
}

double EngineRuntime::InterpolationAlpha() const
{
    return accumulator_/fixedStepSeconds_;
}
}
