#pragma once

namespace UI
{
    void AddDrawCallback(void(__stdcall* a_draw)());  // called while the finished frame is drawn, menu open or not
    void Register();          // adds the page to SKSE Menu Framework
    void LoadFromSettings();  // fills the sliders from the saved settings
}
