#pragma once

#include "engine_scene.h"
#include "engine_input.h"
#include "engine_system.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace absenscraft
{
    class EngineRuntime
    {
    public:
        using FixedUpdate = std::function<void(EngineScene&, double)>;

        explicit EngineRuntime(double fixedStepSeconds = 1.0 / 60.0, size_t maxStepsPerAdvance = 8);
        ~EngineRuntime();

        bool Start();
        void Stop();
        bool AddSystem(std::unique_ptr<EngineSystem> system);
        size_t Advance(double elapsedSeconds);
        size_t Advance(double elapsedSeconds, const FixedUpdate& update);

        bool IsRunning() const { return running_; }
        double FixedStepSeconds() const { return fixedStepSeconds_; }
        double InterpolationAlpha() const;
        uint64_t TickCount() const { return tickCount_; }
        uint64_t DroppedBacklogCount() const { return droppedBacklogCount_; }

        EngineScene& Scene() { return scene_; }
        const EngineScene& Scene() const { return scene_; }
        EngineInputState& Input() { return input_; }
        const EngineInputState& Input() const { return input_; }

    private:
        EngineScene scene_;
        EngineInputState input_;
        double fixedStepSeconds_;
        double accumulator_ = 0.0;
        size_t maxStepsPerAdvance_;
        std::vector<std::unique_ptr<EngineSystem>> systems_;
        size_t activeSystemCount_ = 0;
        uint64_t tickCount_ = 0;
        uint64_t droppedBacklogCount_ = 0;
        bool running_ = false;
    };
}
