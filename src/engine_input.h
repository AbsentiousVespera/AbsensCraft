#pragma once

#include <array>
#include <cstddef>

namespace absenscraft
{
    // Frame-based input snapshot shared with fixed-step systems. Window backends
    // feed events; systems can poll held state or consume an edge once.
    class EngineInputState
    {
    public:
        static constexpr size_t KeyCount = 256;
        static constexpr size_t MouseButtonCount = 5;

        void SetKey(int key, bool down)
        {
            if(key<0||static_cast<size_t>(key)>=KeyCount) return;
            const size_t index=static_cast<size_t>(key);
            if(down&&!keys_[index]) pressed_[index]=true;
            if(!down&&keys_[index]) released_[index]=true;
            keys_[index]=down;
        }
        bool KeyDown(int key) const { return Valid(key)&&keys_[static_cast<size_t>(key)]; }
        bool KeyPressed(int key) const { return Valid(key)&&pressed_[static_cast<size_t>(key)]; }
        bool KeyReleased(int key) const { return Valid(key)&&released_[static_cast<size_t>(key)]; }
        bool ConsumeKeyPressed(int key)
        {
            if(!Valid(key)) return false;
            bool& pressed=pressed_[static_cast<size_t>(key)];
            const bool result=pressed; pressed=false; return result;
        }
        void SetMouseButton(size_t button,bool down)
        {
            if(button>=MouseButtonCount) return;
            if(down&&!mouseButtons_[button]) mousePressed_[button]=true;
            if(!down&&mouseButtons_[button]) mouseReleased_[button]=true;
            mouseButtons_[button]=down;
        }
        bool MouseButtonDown(size_t button) const { return button<MouseButtonCount&&mouseButtons_[button]; }
        bool MouseButtonPressed(size_t button) const { return button<MouseButtonCount&&mousePressed_[button]; }
        bool MouseButtonReleased(size_t button) const { return button<MouseButtonCount&&mouseReleased_[button]; }
        bool ConsumeMouseButtonPressed(size_t button)
        {
            if(button>=MouseButtonCount) return false;
            bool& pressed=mousePressed_[button];
            const bool result=pressed; pressed=false; return result;
        }
        void SetMousePosition(float x,float y) { mouseX_=x; mouseY_=y; }
        float MouseX() const { return mouseX_; }
        float MouseY() const { return mouseY_; }
        void AddWheelDelta(float delta) { wheelDelta_+=delta; }
        float WheelDelta() const { return wheelDelta_; }
        void EndFrame()
        {
            pressed_.fill(false); released_.fill(false);
            mousePressed_.fill(false); mouseReleased_.fill(false);
            wheelDelta_=0.0f;
        }
        void Clear()
        {
            keys_.fill(false); pressed_.fill(false); released_.fill(false);
            mouseButtons_.fill(false); mousePressed_.fill(false); mouseReleased_.fill(false);
            wheelDelta_=0.0f;
        }
    private:
        static bool Valid(int key) { return key>=0&&static_cast<size_t>(key)<KeyCount; }
        std::array<bool,KeyCount> keys_{};
        std::array<bool,KeyCount> pressed_{};
        std::array<bool,KeyCount> released_{};
        std::array<bool,MouseButtonCount> mouseButtons_{};
        std::array<bool,MouseButtonCount> mousePressed_{};
        std::array<bool,MouseButtonCount> mouseReleased_{};
        float mouseX_=0.0f,mouseY_=0.0f,wheelDelta_=0.0f;
    };
}
