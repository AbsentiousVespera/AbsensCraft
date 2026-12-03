#pragma once

#include "engine_scene.h"

namespace absenscraft
{
    class EngineSystem
    {
    public:
        virtual ~EngineSystem() = default;
        virtual const char* Name() const { return "Engine System"; }
        virtual void OnStart(EngineScene&) {}
        virtual void FixedUpdate(EngineScene& scene,double fixedDeltaSeconds) = 0;
        virtual void OnStop(EngineScene&) noexcept {}
    };
}
