#pragma once

#include <imgui.h>

// Sizes are in px times the display scale `px`.
namespace fo76mm::ui::panel {
    // Always pair with End().
    bool Begin(const char* id, ImVec2 pos, ImVec2 pivot, float width, float maxHeight, float px,
               ImGuiWindowFlags extra = 0);
    void End();

    void Heading(const char* text);
    void SubHeading(const char* text);
    void Note(const char* text);

    // At least 36 px tall unless `height` is given.
    bool Button(const char* label, bool on, float px, bool enabled = true, float height = 0, float width = 0);
    bool Toggle(const char* label, bool on, float px);
    void CardRule(float px);
    bool ListRow(const char* label, float px);
}
