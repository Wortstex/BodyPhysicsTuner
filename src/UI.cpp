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
        Tuning    g_working{};           // what the SMP sliders show
        bool      g_changed = false;     // an SMP value changed this frame -> apply
        bool      g_comparing = false;
        CbpcTunes g_cbpc{};              // what the CBPC sliders show
        bool      g_cbpcChanged = false;
        int       g_cbpcFile = 0;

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

        constexpr int kLog = ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp;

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
            "0 = no gravity   1 = normal   2-5 = extra heavy\n\n"
            "Gravity only shows if the springs let it: if nothing happens, lower Firmness or use Let it hang." };
        constexpr Help kHangHelp{ "Let it hang",
            "One slider for a hanging, hair-like drop: along the up/down axis the spring gets much softer and "
            "gets more room downward, and the file's gravity is pulled toward full gravity.\n\n"
            "The part keeps its shape and drops as a whole.\n"
            "0 = off   0.5 = clear drop   1 = hangs freely\n\n"
            "Wrong direction? Change the axis under Advanced > Let it hang axis." };
        constexpr Help kWeightHelp{ "Weight",
            "How heavy the part is.\n"
            "Heavier = gravity pulls it lower, and it swings slower and longer.\n\n"
            "x1 = as the file has it   x1.5 = fuller, heavier look" };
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
            "Lower = soft, moves more, gravity pulls it further\n"
            "Below x0.2 gravity really starts to show." };
        constexpr Help kRangeHelp{ "Range",
            "How far the part is allowed to move, in every direction.\n\n"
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

        PartTune MakePreset(bool a_gravityOn, float a_gravity, float a_weight, float a_sag, float a_calm, float a_firm, float a_range, float a_bounce, float a_hang)
        {
            PartTune t;
            t.customGravity = a_gravityOn;
            t.gravity = a_gravity;
            t.weight = a_weight;
            t.sag = a_sag;
            t.calm = a_calm;
            t.firmness = a_firm;
            t.range = a_range;
            t.bounce = a_bounce;
            t.hang = a_hang;
            return t;
        }

        const std::array<Preset, 6> kPresets{ {
            { "Original", "Exactly what the physics file has.", PartTune{} },
            { "Natural gravity", "Real gravity, less built-in droop. Looks right standing and lying down.",
                MakePreset(true, 1.0f, 1.0f, 0.4f, 1.3f, 0.5f, 1.4f, 1.0f, 0.0f) },
            { "Heavy & calm", "Heavier, hangs lower, settles quickly. Little jiggle.",
                MakePreset(true, 1.2f, 1.5f, 0.5f, 1.8f, 0.45f, 1.6f, 0.6f, 0.2f) },
            { "Hanging (hair-like)", "Drops as a whole and follows gravity in every pose.",
                MakePreset(true, 1.5f, 1.3f, 0.2f, 1.6f, 0.6f, 1.8f, 0.5f, 0.8f) },
            { "Firm", "Holds its shape, moves little.",
                MakePreset(true, 0.4f, 1.0f, 0.8f, 1.3f, 1.8f, 0.75f, 0.8f, 0.0f) },
            { "Soft & bouncy", "Light, soft and lively.",
                MakePreset(false, 0.5f, 0.9f, 1.0f, 0.6f, 0.6f, 1.3f, 1.5f, 0.0f) },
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

        void Label(const char* a_text, float a_column)
        {
            AlignTextToFramePadding();
            Text("%s", a_text);
            SameLine(GetFontSize() * a_column);
            SetNextItemWidth(-GetFontSize() * 2.5f);
        }

        void SliderRow(const char* a_id, const Help& a_help, float* a_value, float a_min, float a_max, const char* a_format, int a_flags)
        {
            Label(a_help.label, 8.0f);
            SliderFloat(a_id, a_value, a_min, a_max, a_format, a_flags);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(a_help.label, a_help.text);
        }

        // label | X Y Z sliders | (?)
        void AxisRow(const char* a_id, const char* a_label, const char* a_help, Axis3& a_value, float a_min, float a_max, const char* a_format, int a_flags)
        {
            Label(a_label, 12.0f);
            float v[3] = { a_value.x, a_value.y, a_value.z };
            if (SliderFloat3(a_id, v, a_min, a_max, a_format, a_flags)) {
                a_value = Axis3{ v[0], v[1], v[2] };
            }
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(a_label, a_help);
        }

        void OneRow(const char* a_id, const char* a_label, const char* a_help, float& a_value, float a_min, float a_max, const char* a_format, int a_flags)
        {
            Label(a_label, 12.0f);
            SliderFloat(a_id, &a_value, a_min, a_max, a_format, a_flags);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(a_label, a_help);
        }

        ImVec2 Offset(ImVec2 a, float x, float y) { return ImVec2{ a.x + x, a.y + y }; }

        // ---------------- the body diagram ----------------
        void DrawBody(Part a_part, int a_bones, int a_springs, const std::vector<std::string>& a_names)
        {
            constexpr float w = 160.0f;
            constexpr float h = 300.0f;
            ImVec2 origin{};
            GetCursorScreenPos(&origin);
            auto* list = GetWindowDrawList();
            const float c = w * 0.5f;

            auto pos = [&](float x, float y) { return Offset(origin, x, y); };
            auto rect = [&](float x0, float y0, float x1, float y1, ImU32 color, float round) {
                Draw::AddRectFilled(list, pos(x0, y0), pos(x1, y1), color, round, 0);
            };
            auto circle = [&](float x, float y, float r, ImU32 color) { Draw::AddCircleFilled(list, pos(x, y), r, color, 24); };
            auto ellipse = [&](float x, float y, float rx, float ry, ImU32 color) {
                Draw::AddEllipseFilled(list, pos(x, y), ImVec2{ rx, ry }, color, 0.0f, 24);
            };

            rect(0, 0, w, h, kPanel, 8.0f);

            auto is = [&](Part p) { return a_part == p; };
            auto col = [&](Part p) { return is(p) ? kHighlight : kBodyBase; };

            const ImU32 buttCol = is(Part::Butt) ? kHighlight : kBodyBack;  // behind the hips in this front view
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

            if (a_springs >= 0) {
                TextWrapped("Affects %d bones, %d springs", a_bones, a_springs);
            } else {
                TextWrapped("Affects %d CBPC nodes", a_bones);
            }
            if (IsItemHovered() && !a_names.empty()) {
                if (BeginTooltip()) {
                    for (const auto& name : a_names) {
                        Text("%s", name.c_str());
                    }
                    EndTooltip();
                }
            }
        }

        // ---------------- advanced SMP settings ----------------
        void AdvancedSection(PartTune& t)
        {
            auto& a = t.adv;
            const char* mulFmt = "x%.2f";

            TextWrapped("%s", "Every SMP setting, per direction (X = sideways, Y = forward/back, Z = up/down for 3BA). x1 / 0 = as the file has it.");

            SeparatorText("Movement room");
            AxisRow("##lower", "Room - (down/back/left)", "How far it may move in the negative direction of each axis.\nFor 3BA, Z- is downward: raise Z to let it drop further.", a.lowerLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##upper", "Room + (up/fwd/right)", "How far it may move in the positive direction of each axis.", a.upperLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##angLower", "Tilt room -", "How far it may rotate (negative direction) around each axis.", a.angLowerLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##angUpper", "Tilt room +", "How far it may rotate (positive direction) around each axis.", a.angUpperLimit, 0.05f, 6.0f, mulFmt, kLog);

            SeparatorText("Spring strength");
            AxisRow("##stiff", "Stiffness", "How hard the spring pulls it back, per axis.\nLower Z = it sags/drops more under gravity.", a.stiffness, 0.01f, 10.0f, mulFmt, kLog);
            AxisRow("##angStiff", "Tilt stiffness", "How hard it is pulled back to its original tilt.", a.angStiffness, 0.01f, 10.0f, mulFmt, kLog);

            SeparatorText("Settling");
            AxisRow("##springDamp", "Spring damping", "Slows movement along each axis. Higher = settles faster, less wobble.", a.springDamping, 0.05f, 10.0f, mulFmt, kLog);
            AxisRow("##angDamp", "Tilt damping", "Slows tilting. Higher = less rocking.", a.angSpringDamping, 0.05f, 10.0f, mulFmt, kLog);

            SeparatorText("Resting position");
            AxisRow("##restOffset", "Rest offset", "Moves where the part rests, in game units (1 unit = about 1.4 cm).\nZ negative = rests lower. Fixed to the body, unlike gravity.", a.restOffset, -10.0f, 10.0f, "%+.2f", ImGuiSliderFlags_AlwaysClamp);
            AxisRow("##restAngle", "Rest tilt", "Tilts the resting position, in radians (0.1 = about 6 degrees).", a.restAngle, -1.0f, 1.0f, "%+.2f", ImGuiSliderFlags_AlwaysClamp);

            SeparatorText("Bounce at limits");
            AxisRow("##linBounce", "Bounce", "Rebound when it hits its movement limit, per axis.", a.linBounce, 0.0f, 4.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);
            AxisRow("##angBounce", "Tilt bounce", "Rebound when it hits its tilt limit.", a.angBounce, 0.0f, 4.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);

            SeparatorText("Bone");
            AxisRow("##inertia", "Inertia", "Resistance to rotating, per axis. Higher = turns slower and steadier.", a.inertia, 0.05f, 10.0f, mulFmt, kLog);
            AxisRow("##com", "Center of mass", "Moves the bone's balance point, in game units. Changes how it swings, like a pendulum.", a.comOffset, -5.0f, 5.0f, "%+.2f", ImGuiSliderFlags_AlwaysClamp);
            OneRow("##friction", "Friction", "How much it grips instead of sliding when it touches something.", a.friction, 0.0f, 5.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);
            OneRow("##rolling", "Rolling friction", "Resistance to rolling along a surface.", a.rollingFriction, 0.0f, 5.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);
            OneRow("##margin", "Collision padding", "Invisible padding around this part's collision. Higher = touches things sooner, sinks in less.", a.marginMultiplier, 0.0f, 10.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);

            SeparatorText("Let it hang axis");
            Label("Axis", 12.0f);
            bool axisChanged = RadioButton("X##hangX", &t.hangAxis, 0);
            SameLine();
            axisChanged |= RadioButton("Y##hangY", &t.hangAxis, 1);
            SameLine();
            axisChanged |= RadioButton("Z (up/down)##hangZ", &t.hangAxis, 2);
            if (axisChanged) {
                g_changed = true;
            }
            HelpMarker("Let it hang axis", "Which axis is up/down for these bones. For 3BA it's Z. If Let it hang moves the part sideways, try another axis.");

            Spacing();
            if (SmallButton("Reset advanced")) {
                a = Advanced{};
                t.hangAxis = 2;
                g_changed = true;
            }
        }

        // ---------------- one SMP body part tab ----------------
        void PartTab(Part a_part, const PhysicsXml::PartInfo& a_info)
        {
            auto& t = g_working.parts[static_cast<int>(a_part)];

            ImVec2 avail{};
            GetContentRegionAvail(&avail);
            const float diagramWidth = 175.0f;

            BeginChild("##controls", ImVec2{ avail.x - diagramWidth, 0 }, 0, 0);
            {
                Label("Preset", 8.0f);
                if (BeginCombo("##preset", "Choose a starting point...")) {
                    for (const auto& preset : kPresets) {
                        if (Selectable(preset.name, false)) {
                            const auto keepAxis = t.hangAxis;
                            t = preset.tune;
                            t.hangAxis = keepAxis;
                            g_changed = true;
                        }
                        SetItemTooltip("%s", preset.tip);
                    }
                    EndCombo();
                }
                HelpMarker("Presets", "Sets the main sliders of this body part at once. Fine-tune afterwards.");

                Spacing();

                // gravity: checkbox + slider
                AlignTextToFramePadding();
                Text("%s", kGravityHelp.label);
                SameLine(GetFontSize() * 8.0f);
                if (Checkbox("##customGravity", &t.customGravity)) {
                    g_changed = true;
                }
                SameLine();
                SetNextItemWidth(-GetFontSize() * 2.5f);
                BeginDisabled(!t.customGravity);
                std::string gravityFormat = t.customGravity ? "%.2f" : std::format("file: {:.2f}", a_info.fileGravity);
                float shown = t.customGravity ? t.gravity : a_info.fileGravity;
                if (SliderFloat("##gravity", &shown, 0.0f, 5.0f, gravityFormat.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
                    if (t.customGravity) {
                        t.gravity = shown;
                    }
                }
                if (IsItemDeactivatedAfterEdit()) {
                    g_changed = true;
                }
                EndDisabled();
                HelpMarker(kGravityHelp.label, kGravityHelp.text);

                SliderRow("##hang", kHangHelp, &t.hang, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderRow("##weight", kWeightHelp, &t.weight, 0.1f, 10.0f, "x%.2f", kLog);
                SliderRow("##sag", kSagHelp, &t.sag, 0.0f, 3.0f, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderRow("##calm", kCalmHelp, &t.calm, 0.1f, 10.0f, "x%.2f", kLog);
                SliderRow("##firmness", kFirmHelp, &t.firmness, 0.01f, 10.0f, "x%.2f", kLog);
                SliderRow("##range", kRangeHelp, &t.range, 0.1f, 6.0f, "x%.2f", kLog);
                SliderRow("##bounce", kBounceHelp, &t.bounce, 0.0f, 4.0f, "x%.2f", ImGuiSliderFlags_AlwaysClamp);

                Spacing();
                if (SmallButton("Reset this part")) {
                    t = PartTune{};
                    g_changed = true;
                }

                Spacing();
                if (CollapsingHeader("Advanced - every SMP setting", 0)) {
                    AdvancedSection(t);
                }
            }
            EndChild();

            SameLine();
            BeginChild("##diagram", ImVec2{ diagramWidth - 8.0f, 0 }, 0, 0);
            DrawBody(a_part, a_info.bones, a_info.springs, a_info.boneNames);
            EndChild();
        }

        // ---------------- collision tab ----------------
        void CollisionTab(const PhysicsXml::File& a_file)
        {
            TextWrapped("%s",
                "Collision shapes keep parts from passing through each other.\n"
                "Padding: pushes things apart sooner. Ignores: a shape doesn't collide with the ticked tags. "
                "Untick one to make them collide (for example the body with the breasts) - this stops sinking in, "
                "but can cause shaking. Change one thing at a time.");
            Spacing();

            for (const auto& shape : a_file.shapes) {
                PushID(shape.name.c_str());
                // work on a copy so untouched shapes don't count as "unsaved changes"
                const auto found = g_working.shapes.find(shape.name);
                ShapeTune  tune = found != g_working.shapes.end() ? found->second : ShapeTune{};
                std::string header = std::format("{}  ({})", shape.name, shape.tags.empty() ? std::string("no tag") : shape.tags.front());
                if (CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    std::string marginFmt = std::format("x%.2f (file {:.3g})", shape.margin);
                    Label("Padding", 8.0f);
                    SliderFloat("##margin", &tune.margin, 0.1f, 50.0f, marginFmt.c_str(), kLog);
                    if (IsItemDeactivatedAfterEdit()) {
                        g_changed = true;
                    }
                    HelpMarker("Padding", "Invisible padding around the shape. Higher = other things stop further away. Too high looks like hovering.");

                    std::string penFmt = std::format("x%.2f (file {:.3g})", shape.penetration);
                    Label("Sink-in allowed", 8.0f);
                    SliderFloat("##pen", &tune.penetration, 0.05f, 20.0f, penFmt.c_str(), kLog);
                    if (IsItemDeactivatedAfterEdit()) {
                        g_changed = true;
                    }
                    HelpMarker("Sink-in allowed", "How deep something may sink in before it's pushed out. Lower = stricter, but can jitter.");

                    if (!shape.noCollideTags.empty()) {
                        AlignTextToFramePadding();
                        Text("%s", "Ignores collisions with:");
                        for (const auto& tag : shape.noCollideTags) {
                            const bool allowed = std::ranges::find(tune.allowTags, tag) != tune.allowTags.end();
                            bool       ignored = !allowed;
                            SameLine();
                            if (Checkbox(tag.c_str(), &ignored)) {
                                if (ignored) {
                                    std::erase(tune.allowTags, tag);
                                } else {
                                    tune.allowTags.push_back(tag);
                                }
                                g_changed = true;
                            }
                        }
                    }
                }
                if (tune == ShapeTune{}) {
                    g_working.shapes.erase(shape.name);
                } else {
                    g_working.shapes[shape.name] = tune;
                }
                PopID();
            }

            Spacing();
            if (SmallButton("Reset collision")) {
                g_working.shapes.clear();
                g_changed = true;
            }
        }

        // ---------------- CBPC tab ----------------
        void CbpcTab(const Tuner::Snapshot& a_snap)
        {
            auto& settings = Settings::Get();
            const auto& files = a_snap.cbpcFiles;

            TextWrapped("%s",
                "CBPC moves the body parts that are not on SMP. These sliders change CBPC's own config file "
                "(the original is backed up) and CBPC reloads it right away.");
            TextColored(kYellow, "%s", "CBPC has no per-character settings: changes here affect everyone using this file.");
            Spacing();

            g_cbpcFile = std::clamp(g_cbpcFile, 0, static_cast<int>(files.size()) - 1);
            const auto& file = files[g_cbpcFile];

            Label("Config file", 8.0f);
            if (BeginCombo("##cbpcFile", file->name.c_str())) {
                for (int i = 0; i < static_cast<int>(files.size()); ++i) {
                    if (Selectable(files[i]->name.c_str(), i == g_cbpcFile)) {
                        g_cbpcFile = i;
                    }
                }
                EndCombo();
            }
            HelpMarker("Config file", "CBPC's bounce config files found in Data\\SKSE\\Plugins. 3BA usually installs several (breasts, butt, belly...).");

            ImVec2 avail{};
            GetContentRegionAvail(&avail);
            const float diagramWidth = 175.0f;
            Part        shownPart = Part::Other;
            int         shownNodes = 0;
            std::vector<std::string> shownNames;

            BeginChild("##cbpcControls", ImVec2{ avail.x - diagramWidth, 0 }, 0, 0);
            bool anyPart = false;
            for (int i = 0; i < kPartCount; ++i) {
                const auto& info = file->parts[i];
                if (info.nodes.empty()) {
                    continue;
                }
                anyPart = true;
                const auto part = static_cast<Part>(i);
                std::string header = std::format("{} - {} nodes", PartName(part), info.nodes.size());
                PushID(i);
                if (CollapsingHeader(header.c_str(), 0)) {
                    shownPart = part;
                    shownNodes = static_cast<int>(info.nodes.size());
                    shownNames = info.nodes;
                    for (const auto& param : info.params) {
                        auto& tune = g_cbpc[Cbpc::Key(file->name, part, param.name)];
                        PushID(param.name.c_str());
                        Label(param.name.c_str(), 10.0f);
                        if (param.allZero) {
                            std::string fmt = "set to %.3f (file 0)";
                            SliderFloat("##v", &tune.add, -20.0f, 20.0f, fmt.c_str(), ImGuiSliderFlags_AlwaysClamp);
                        } else {
                            std::string fmt = std::format("x%.2f (file {:.3g})", param.sample);
                            SliderFloat("##v", &tune.mul, 0.05f, 10.0f, fmt.c_str(), kLog);
                        }
                        if (IsItemDeactivatedAfterEdit()) {
                            g_cbpcChanged = true;
                        }
                        HelpMarker(param.name.c_str(), Cbpc::Describe(param.name));
                        PopID();
                    }
                }
                PopID();
            }
            if (!anyPart) {
                TextWrapped("%s", "No physics values found in this file.");
            }
            EndChild();

            SameLine();
            BeginChild("##cbpcDiagram", ImVec2{ diagramWidth - 8.0f, 0 }, 0, 0);
            DrawBody(shownPart, shownNodes, -1, shownNames);
            EndChild();

            bool applyNow = g_cbpcChanged && settings.livePreview;
            if (!settings.livePreview) {
                if (Button("Apply to CBPC")) {
                    applyNow = true;
                }
                SameLine();
            }
            if (Button("Restore original CBPC file")) {
                std::erase_if(g_cbpc, [&](const auto& entry) { return entry.first.starts_with(file->name + "|"); });
                settings.cbpc = g_cbpc;
                settings.Save();
                Tuner::RestoreCbpc(file);
            }
            SetItemTooltip("%s", "Puts back the file exactly as it was before the tuner changed it.");
            if (!a_snap.cbpcStatus.empty()) {
                TextDisabled("%s", a_snap.cbpcStatus.c_str());
            }

            if (applyNow) {
                g_cbpcChanged = false;
                std::erase_if(g_cbpc, [](const auto& entry) { return entry.second == CbpcTune{}; });
                settings.cbpc = g_cbpc;
                settings.Save();
                Tuner::ApplyCbpc(file, g_cbpc);
            }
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
            if (snap.tuningActive) {
                TextDisabled("Last change: %d values different from the original file", snap.lastChangedValues);
                SetItemTooltip("Your character now uses: %s", snap.activeFile.c_str());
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

            AlignTextToFramePadding();
            Text("Use my tuning:");
            SameLine();
            int mode = static_cast<int>(settings.mode);
            bool modeChanged = RadioButton("On my character", &mode, static_cast<int>(Mode::Player));
            SameLine();
            modeChanged |= RadioButton("Off", &mode, static_cast<int>(Mode::Off));
            HelpMarker("Use my tuning",
                "On my character: your saved SMP tuning is put on automatically after loading a save, after RaceMenu and after re-equipping.\n\n"
                "Off: your character uses the file's original SMP physics.\n\n"
                "Only your character is changed. NPCs keep their own physics. (CBPC changes are separate, see the CBPC tab.)");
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
            }

            if (BeginTabBar("##parts", 0)) {
                if (snap.file) {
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
                    if (!snap.file->shapes.empty() && BeginTabItem("Collision", nullptr, 0)) {
                        CollisionTab(*snap.file);
                        EndTabItem();
                    }
                }
                if (!snap.cbpcFiles.empty() && BeginTabItem("CBPC", nullptr, 0)) {
                    CbpcTab(snap);
                    EndTabItem();
                }
                EndTabBar();
            }

            if (!snap.file) {
                return;
            }

            Separator();

            // bottom bar (SMP)
            if (Checkbox("Live preview", &settings.livePreview)) {
                settings.Save();
            }
            HelpMarker("Live preview",
                "On: every change shows on your character about a second after you let go of a slider.\n"
                "Off: SMP changes wait until you press Apply.");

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
        g_cbpc = Settings::Get().cbpc;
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
