#pragma once
#include "pch.h"

namespace fo76mm {
    // Sits before vanilla MenuControls and disables the map key's event so the Pip-Boy does not also open.
    class MapHotkey : public RE::BSInputEventUser {
    public:
        static MapHotkey* GetSingleton();
        static void Register();
        // Hold to show: the press that raised the arm ended without a release, which losing the window's focus does.
        static bool HoldLost();

        bool ShouldHandleEvent(const RE::InputEvent* a_event) override;
        void OnButtonEvent(const RE::ButtonEvent* a_event) override;
    };
}
