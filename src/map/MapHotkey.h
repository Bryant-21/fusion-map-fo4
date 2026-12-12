#pragma once
#include "pch.h"

namespace fo76mm {
    // Sits before vanilla MenuControls and disables the map key's event so the Pip-Boy does not also open.
    class MapHotkey : public RE::BSInputEventUser {
    public:
        static MapHotkey* GetSingleton();
        static void Register();

        bool ShouldHandleEvent(const RE::InputEvent* a_event) override;
        void OnButtonEvent(const RE::ButtonEvent* a_event) override;
    };
}
