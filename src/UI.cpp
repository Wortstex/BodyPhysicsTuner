#include "UI.h"

#include "Settings.h"
#include "Tuner.h"

#include "SKSEMenuFramework.h"

namespace UI
{
    namespace
    {
        using namespace ImGuiMCP;
        namespace Draw = ImGuiMCP::ImDrawListManager;

        // ---------------- state (only touched by the menu) ----------------
        TuneSet g_working{};       // what the sliders show
        bool    g_changed = false;  // something changed this frame -> apply
        bool    g_comparing = false;

        // ---------------- colors ----------------
        constexpr ImVec4 kGreen{ 0.45f, 0.85f, 0.45f, 1.0f };
        constexpr ImVec4 kYellow{ 0.95f, 0.80f, 0.35f, 1.0f };
        constexpr ImVec4 kRed{ 0.95f, 0.45f, 0.40f, 1.0f };
        constexpr ImVec4 kGrey{ 0.60f, 0.60f, 0.65f, 1.0f };

        const ImU32 kBodyBase = IM_COL32(85, 85, 96, 255);
        const ImU32 kBodyBack = IM_COL32(85, 85, 96, 110);
        const ImU32 kHighlight = IM_COL32(255, 165, 60, 255);
        const ImU32 kPanel = IM_COL32(25, 25, 30, 170);
        const ImU32 kLabel = IM_COL32(230, 230, 235, 255);

        // ---------------- help texts ----------------
        struct Help
        {
            const char* label;
            const char* text;
        };

        constexpr Help kGravityHelp{ "Real gravity",
            "Pulls this part toward the floor, wherever the floor is.\n"
            "Standing it hangs down; lying on your back it falls toward the floor, not toward your feet.\n\n"
            "Tick the box to use your own value instead of the file's.\n"
            "0 = no gravity   0.5-0.9 = natural   1.2+ = very heavy" };
        constexpr Help kWeightHelp{ "Weight",
            "How heavy the part is.\n"
            "Heavier = gravity pulls it lower, and it swings slower and longer.\n\n"
            "x1.0 = as the file has it   x1.3 = fuller, heavier look" };
        constexpr Help kSagHelp{ "Sag",
            "The droop that is built into the file.\n"
            "It always points toward the feet, even when lying down, which is why it looks wrong in some poses.\n\n"
            "Tip: lower Sag and use Real gravity instead for natural results in every pose.\n"
            "x0 = no built-in droop   x1 = as the file has it" };
        constexpr Help kCalmHelp{ "Calm",
            "How quickly movement settles down.\n\n"
            "Higher = stops wobbling sooner (heavy, calm)\n"
            "Lower = keeps jiggling longer" };
        constexpr Help kFirmHelp{ "Firmness",
            "How strongly the part springs back to its shape.\n\n"
            "Higher = firm, moves less, sags less\n"
            "Lower = soft, moves more, gravity pulls it further" };
        constexpr Help kRangeHelp{ "Range",
            "How far the part is allowed to move.\n\n"
            "Lower = contained movement\n"
            "Higher = more freedom, and more room for gravity\n"
            "Very high values can stretch the body." };
        constexpr Help kBounceHelp{ "Bounce",
            "How much it rebounds when it reaches its limit or touches something.\n\n"
            "Lower = soft stop\n"
            "Higher = springy rebound" };

        // ---------------- presets ----------------
        struct Preset
        {
            const char* name;
            const char* tip;
            PartTune    tune;
        };

        const std::array<Preset, 5> kPresets{ {
            { "Original", "Exactly what the physics file has.", PartTune{} },
            { "Natural gravity", "Real gravity, less built-in droop. Looks right standing and lying down.",
                PartTune{ true, 0.6f, 1.0f, 0.5f, 1.3f, 1.0f, 1.1f, 1.0f } },
            { "Heavy & calm", "Heavier, hangs lower, settles quickly. Little jiggle.",
                PartTune{ true, 0.75f, 1.4f, 0.6f, 1.7f, 0.9f, 1.15f, 0.6f } },
            { "Firm", "Holds its shape, moves little.",
                PartTune{ true, 0.3f, 1.0f, 0.8f, 1.3f, 1.6f, 0.75f, 0.8f } },
            { "Soft & bouncy", "Light, soft and lively.",
                PartTune{ false, 0.5f, 0.9f, 1.0f, 0.7f, 0.7f, 1.2f, 1.4f } },
        } };

        // ---------------- small helpers ----------------
        void HelpMarker(const char* a_title, const char* a_text)
        {
            SameLine();
            TextDisabled("(?)");
            if (IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                if (BeginTooltip()) {
                    PushTextWrapPos(GetFontSize() * 28.0f);
                    TextColored(kYellow, "%s", a_title);
                    TextUnformatted(a_text);
                    PopTextWrapPos();
                    EndTooltip();
                }
            }
        }

        // label | slider | (?) on one row. Returns true when the user finished changing the value.
        void SliderRow(const char* a_id, const Help& a_help, float* a_value, float a_min, float a_max, const char* a_format)
        {
            AlignTextToFramePadding();
            Text("%s", a_help.label);
            SameLine(GetFontSize() * 7.5f);
            SetNextItemWidth(-GetFontSize() * 2.5f);
            SliderFloat(a_id, a_value, a_min, a_max, a_format, ImGuiSliderFlags_AlwaysClamp);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(a_help.label, a_help.text);
        }

        ImVec2 Offset(ImVec2 a, float x, float y) { return ImVec2{ a.x + x, a.y + y }; }

        // ---------------- the body diagram ----------------
        void DrawBody(Part a_part, const PhysicsXml::PartInfo& a_info)
        {
            constexpr float w = 160.0f;
            constexpr float h = 300.0f;
            ImVec2 origin{};
            GetCursorScreenPos(&origin);
            auto* list = GetWindowDrawList();
            const float c = w * 0.5f;

            auto pos = [&](float x, float y) { return Offset(origin, x, y); };
            auto rect = [&](float x0, float y0, float x1, float y1, ImU32 col, float round) {
                Draw::AddRectFilled(list, pos(x0, y0), pos(x1, y1), col, round, 0);
            };
            auto circle = [&](float x, float y, float r, ImU32 col) { Draw::AddCircleFilled(list, pos(x, y), r, col, 24); };
            auto ellipse = [&](float x, float y, float rx, float ry, ImU32 col) {
                Draw::AddEllipseFilled(list, pos(x, y), ImVec2{ rx, ry }, col, 0.0f, 24);
            };

            rect(0, 0, w, h, kPanel, 8.0f);

            auto is = [&](Part p) { return a_part == p; };
            auto col = [&](Part p) { return is(p) ? kHighlight : kBodyBase; };

            // back side first (butt is behind the hips in this front view)
            const ImU32 buttCol = is(Part::Butt) ? kHighlight : kBodyBack;
            circle(c - 17, 172, 15, buttCol);
            circle(c + 17, 172, 15, buttCol);

            circle(c, 30, 16, kBodyBase);                         // head
            rect(c - 6, 44, c + 6, 56, kBodyBase, 2);             // neck
            rect(c - 44, 60, c - 33, 150, kBodyBase, 5);          // arms
            rect(c + 33, 60, c + 44, 150, kBodyBase, 5);
            rect(c - 30, 54, c + 30, 150, kBodyBase, 10);         // torso
            rect(c - 34, 146, c + 34, 180, kBodyBase, 8);         // hips
            rect(c - 30, 180, c - 6, 290, col(Part::Legs), 8);    // legs
            rect(c + 6, 180, c + 30, 290, col(Part::Legs), 8);

            circle(c - 14, 84, 13, col(Part::Breasts));           // breasts
            circle(c + 14, 84, 13, col(Part::Breasts));
            ellipse(c, 124, 17, 14, col(Part::Belly));            // belly
            circle(c, 183, 5, col(Part::Genitals));               // genitals

            const char* caption = is(Part::Butt) ? "Butt (back side)" : (is(Part::Other) ? "Other bones" : PartName(a_part));
            Draw::AddText(list, pos(8, h - 20), kLabel, caption, nullptr);

            Dummy(ImVec2{ w, h });

            Text("Affects %d bones, %d springs", a_info.bones, a_info.springs);
            if (IsItemHovered() && !a_info.boneNames.empty()) {
                if (BeginTooltip()) {
                    for (const auto& name : a_info.boneNames) {
                        Text("%s", name.c_str());
                    }
                    EndTooltip();
                }
            }
        }

        // ---------------- one body part tab ----------------
        void PartTab(Part a_part, const PhysicsXml::PartInfo& a_info)
        {
            auto& t = g_working[static_cast<int>(a_part)];

            ImVec2 avail{};
            GetContentRegionAvail(&avail);
            const float diagramWidth = 175.0f;

            BeginChild("##controls", ImVec2{ avail.x - diagramWidth, 0 }, 0, 0);
            {
                // preset picker
                AlignTextToFramePadding();
                Text("Preset");
                SameLine(GetFontSize() * 7.5f);
                SetNextItemWidth(-GetFontSize() * 2.5f);
                if (BeginCombo("##preset", "Choose a starting point...")) {
                    for (const auto& preset : kPresets) {
                        if (Selectable(preset.name, false)) {
                            t = preset.tune;
                            g_changed = true;
                        }
                        SetItemTooltip("%s", preset.tip);
                    }
                    EndCombo();
                }
                HelpMarker("Presets", "Sets all sliders of this body part at once. Fine-tune afterwards.");

                Spacing();

                // gravity: checkbox + slider
                AlignTextToFramePadding();
                Text("%s", kGravityHelp.label);
                SameLine(GetFontSize() * 7.5f);
                if (Checkbox("##customGravity", &t.customGravity)) {
                    g_changed = true;
                }
                SameLine();
                SetNextItemWidth(-GetFontSize() * 2.5f);
                BeginDisabled(!t.customGravity);
                std::string gravityFormat = t.customGravity ? "%.2f" : std::format("file: {:.2f}", a_info.fileGravity);
                float shown = t.customGravity ? t.gravity : a_info.fileGravity;
                if (SliderFloat("##gravity", &shown, 0.0f, 2.0f, gravityFormat.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
                    if (t.customGravity) {
                        t.gravity = shown;
                    }
                }
                if (IsItemDeactivatedAfterEdit()) {
                    g_changed = true;
                }
                EndDisabled();
                HelpMarker(kGravityHelp.label, kGravityHelp.text);

                SliderRow("##weight", kWeightHelp, &t.weight, 0.25f, 3.0f, "x%.2f");
                SliderRow("##sag", kSagHelp, &t.sag, 0.0f, 2.0f, "x%.2f");
                SliderRow("##calm", kCalmHelp, &t.calm, 0.25f, 4.0f, "x%.2f");
                SliderRow("##firmness", kFirmHelp, &t.firmness, 0.25f, 4.0f, "x%.2f");
                SliderRow("##range", kRangeHelp, &t.range, 0.25f, 2.5f, "x%.2f");
                SliderRow("##bounce", kBounceHelp, &t.bounce, 0.0f, 3.0f, "x%.2f");

                Spacing();
                if (SmallButton("Reset this part")) {
                    t = PartTune{};
                    g_changed = true;
                }
            }
            EndChild();

            SameLine();
            BeginChild("##diagram", ImVec2{ diagramWidth - 8.0f, 0 }, 0, 0);
            DrawBody(a_part, a_info);
            EndChild();
        }

        // ---------------- the page ----------------
        void __stdcall Render()
        {
            auto& settings = Settings::Get();
            const auto snap = Tuner::GetSnapshot();
            g_changed = false;

            // status
            const ImVec4 lightColor = snap.light == Tuner::Light::Good ? kGreen :
                                      snap.light == Tuner::Light::Busy ? kYellow :
                                      snap.light == Tuner::Light::Problem ? kRed : kGrey;
            {
                // status light: a small colored dot (drawn, so it works with any font)
                ImVec2 at{};
                GetCursorScreenPos(&at);
                const float size = GetFontSize();
                const auto  dot = IM_COL32(static_cast<int>(lightColor.x * 255), static_cast<int>(lightColor.y * 255),
                     static_cast<int>(lightColor.z * 255), 255);
                Draw::AddCircleFilled(GetWindowDrawList(), ImVec2{ at.x + size * 0.5f, at.y + size * 0.55f }, size * 0.35f, dot, 16);
                Dummy(ImVec2{ size, size });
                SameLine();
                TextWrapped("%s", snap.status.c_str());
            }

            AlignTextToFramePadding();
            Text("Physics file:");
            SameLine();
            TextColored(kYellow, "%s", snap.sourceFile.empty() ? "not found yet" : snap.sourceFile.c_str());
            if (!snap.sourcePath.empty()) {
                SetItemTooltip("%s", snap.sourcePath.c_str());
            }
            SameLine();
            if (SmallButton("Rescan")) {
                Tuner::Rescan();
            }
            HelpMarker("Physics file",
                "The SMP file your character's body uses right now. It is found automatically.\n\n"
                "Not found? Make sure your body's SMP physics is on (for 3BA: its physics toggle), then press Rescan.\n"
                "The file on disk is never changed. The tuner writes its own copy and switches only your character to it.");

            // mode
            AlignTextToFramePadding();
            Text("Use my tuning:");
            SameLine();
            int mode = static_cast<int>(settings.mode);
            bool modeChanged = RadioButton("On my character", &mode, static_cast<int>(Mode::Player));
            SameLine();
            modeChanged |= RadioButton("Off", &mode, static_cast<int>(Mode::Off));
            HelpMarker("Use my tuning",
                "On my character: your saved tuning is put on automatically after loading a save, after RaceMenu and after re-equipping.\n\n"
                "Off: your character uses the file's original physics.\n\n"
                "Only your character is ever changed. NPCs keep their own physics.");
            if (modeChanged) {
                settings.mode = static_cast<Mode>(mode);
                settings.Save();
                g_comparing = false;
                Tuner::SetMode(settings.mode, settings.saved);
            }

            Separator();

            if (snap.paused) {
                TextColored(kYellow, "%s", "Paused while RaceMenu is open. Your tuning comes back when you close it.");
                return;
            }
            if (!snap.file) {
                TextWrapped("%s", "Load a save to start. If your character is loaded and nothing shows up, turn on your body's SMP physics and press Rescan.");
                return;
            }

            // body part tabs
            if (BeginTabBar("##parts", 0)) {
                for (int i = 0; i < kPartCount; ++i) {
                    const auto& info = snap.file->parts[i];
                    if (info.bones == 0) {
                        continue;
                    }
                    if (BeginTabItem(PartName(static_cast<Part>(i)), nullptr, 0)) {
                        PushID(i);
                        PartTab(static_cast<Part>(i), info);
                        PopID();
                        EndTabItem();
                    }
                }
                EndTabBar();
            }

            Separator();

            // bottom bar
            if (Checkbox("Live preview", &settings.livePreview)) {
                settings.Save();
            }
            HelpMarker("Live preview",
                "On: every change shows on your character about a second after you let go of a slider.\n"
                "Off: changes wait until you press Apply.");

            const bool unsaved = g_working != settings.saved;
            if (!settings.livePreview) {
                SameLine();
                if (Button("Apply")) {
                    g_comparing = false;
                    Tuner::Apply(g_working);
                }
            }
            SameLine();
            if (Button("Save")) {
                settings.saved = g_working;
                settings.Save();
                Tuner::SetSaved(settings.saved);
            }
            SetItemTooltip("%s", "Keep these values. With \"On my character\" they are put on automatically from now on.");
            SameLine();
            BeginDisabled(!unsaved);
            if (Button("Undo changes")) {
                g_working = settings.saved;
                g_changed = true;
            }
            EndDisabled();
            SetItemTooltip("%s", "Go back to your last saved values.");
            SameLine();
            if (Button(g_comparing ? "Back to my tuning" : "Compare with original")) {
                g_comparing = !g_comparing;
                if (g_comparing) {
                    Tuner::ShowOriginal();
                } else {
                    Tuner::Apply(g_working);
                }
            }
            SetItemTooltip("%s", "Switch between the file's original physics and your tuning to see the difference.");

            if (unsaved) {
                TextColored(kYellow, "%s", "Unsaved changes");
            }
            TextDisabled("%s", "Only your character is changed. RaceMenu is safe: tuning pauses and comes back after.");

            if (g_changed && settings.livePreview) {
                g_comparing = false;
                Tuner::Apply(g_working);
            }
        }
    }

    void LoadFromSettings()
    {
        g_working = Settings::Get().saved;
    }

    void Register()
    {
        if (!SKSEMenuFramework::IsInstalled() || !BPT_MenuFrameworkModule()) {
            logger::warn("SKSE Menu Framework not found - the menu is not available");
            return;
        }
        SKSEMenuFramework::SetSection("Body Physics Tuner");
        SKSEMenuFramework::AddSectionItem("Tune body physics", Render);
        logger::info("Menu registered");
    }
}
