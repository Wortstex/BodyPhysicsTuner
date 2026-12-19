#include "UI.h"

#include "Npcs.h"
#include "Overlay.h"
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

        // "show on my body": which part the open tab edits this frame
        std::shared_ptr<const PhysicsXml::File> g_overlayFile;
        int                                     g_overlayPart = -1;
        bool                                    g_overlayAxes = false;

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

        // Every help text has the same shape: what it is, what turning it up/down does, an example.
        constexpr Help kGravityHelp{ "Real gravity",
            "WHAT IT IS\n"
            "A pull toward the floor, like in real life. It follows the world, not the body: standing, the part "
            "hangs toward your feet; lying on your back, it falls toward the floor (sideways onto your chest), "
            "not toward your feet.\n\n"
            "Tick the box to use your own value. Unticked, the file's own value is used (shown greyed out).\n\n"
            "HIGHER: the part is pulled down harder, sits lower and swings down more after a jump.\n"
            "LOWER: it floats more, as if lighter. 0 = no gravity at all.\n\n"
            "EXAMPLE: 1.0 = normal Earth gravity. 1.5-2 = clearly heavy, settles low.\n\n"
            "ABOVE 1: FSMP itself never goes above 1.0. For values above 1 the tuner sets gravity to 1 and makes the part "
            "heavier by the same amount instead - the same extra drop, with a slightly slower swing.\n\n"
            "NOTE: gravity fights the springs. If nothing happens, the springs are too strong: "
            "lower Firmness or raise Let it hang." };
        constexpr Help kHangHelp{ "Let it hang",
            "WHAT IT IS\n"
            "A one-slider shortcut for a natural, hanging drop (like hair). Along the up/down direction only, "
            "it makes the spring much softer, gives the part more room downward, and turns the file's gravity up "
            "to full. Side-to-side and forward/back stay as they were.\n\n"
            "HIGHER: the part drops lower and follows gravity in every pose. It keeps its shape and moves as one piece.\n"
            "LOWER: back to how the file holds it up. 0 = off.\n\n"
            "EXAMPLE: 0.3 = a little natural drop. 0.6 = clear hanging. 1.0 = hangs freely, almost only gravity holds it.\n\n"
            "If it moves sideways instead of down, change the axis under Advanced." };
        constexpr Help kWeightHelp{ "Weight",
            "WHAT IT IS\n"
            "How heavy the part is (its mass). Same springs + more weight = it sinks further and moves slower, "
            "exactly like a heavier object on the same spring.\n\n"
            "HIGHER: sits lower, swings slower and longer, takes more to get it moving and more to stop it.\n"
            "LOWER: light and quick, follows your movement almost instantly, sits higher.\n\n"
            "EXAMPLE: x1.5 = fuller, heavier feel when running. x0.6 = light and perky.\n\n"
            "TIP: 'Real size' (Size tab) can set this for you from how big the part really is." };
        constexpr Help kSagHelp{ "Sag",
            "WHAT IT IS\n"
            "The resting droop that is built into the physics file: the part's resting point is moved down "
            "a fixed amount. It's tied to the body, so it always points toward the feet, even when lying down "
            "(that's why it can look wrong in some poses).\n\n"
            "HIGHER: rests lower all the time, in every pose.\n"
            "LOWER: rests closer to the shape you see in BodySlide. x0 = no built-in droop.\n\n"
            "EXAMPLE: x0.4 + Real gravity 1.0 = natural droop standing that also looks right lying down." };
        constexpr Help kCalmHelp{ "Calm",
            "WHAT IT IS\n"
            "How quickly movement dies down after something moves the part (a step, a jump, a hit). "
            "Think of it as how thick the 'air' around the part is.\n\n"
            "HIGHER: one or two swings and it's still. Heavy, calm look.\n"
            "LOWER: keeps wobbling and jiggling for longer after each movement.\n\n"
            "EXAMPLE: x2 = settles almost at once after you stop running. x0.5 = keeps bouncing for a while." };
        constexpr Help kFirmHelp{ "Firmness",
            "WHAT IT IS\n"
            "How strongly the part springs back to its shape and position. This is the main thing that holds "
            "the part up against gravity.\n\n"
            "HIGHER: firm, moves little, barely sags, snaps back fast.\n"
            "LOWER: soft, moves a lot, and gravity can pull it down much further.\n\n"
            "EXAMPLE: x2 = firm and tight. x0.3 = soft. Below x0.2 gravity really starts to show." };
        constexpr Help kRangeHelp{ "Range",
            "WHAT IT IS\n"
            "How far the part may move away from its resting place, in every direction. It's a hard limit: "
            "the part stops when it reaches it, however strong the push or gravity is.\n\n"
            "HIGHER: bigger swings, and more room to drop down under gravity.\n"
            "LOWER: movement stays small and contained, even when running.\n\n"
            "EXAMPLE: if gravity seems to stop halfway, the part is probably hitting this limit: raise Range.\n"
            "Very high values can stretch the skin around the part." };
        constexpr Help kBounceHelp{ "Bounce",
            "WHAT IT IS\n"
            "How much the part rebounds when it hits its movement limit or touches something.\n\n"
            "HIGHER: springy, 'boing' rebound off the limit.\n"
            "LOWER: soft, dead stop, like landing on a pillow.\n\n"
            "EXAMPLE: x0.5 = soft and natural. x2 = bouncy, cartoonish." };

        // advanced rows: each one says what X, Y and Z do.
        // "Show on my body" draws the real directions on your character: X = red, Y = green, Z = blue.
#define BPT_AXES "\n\nTHE THREE NUMBERS (see the red/green/blue arrows on your body):\n"
        constexpr const char* kRoomMinusHelp =
            "WHAT IT IS\nHow far the part may move in the MINUS direction of each arrow before it stops (a hard limit)."
            BPT_AXES
            "X (red): toward one side.\n"
            "Y (green): backward, into the body.\n"
            "Z (blue): DOWN. This is the one that lets it hang lower.\n\n"
            "HIGHER: more room that way.  LOWER: stops sooner that way.\n\n"
            "EXAMPLE: X 1, Y 1, Z 2 = same sideways and front/back, but it can drop twice as far down.";
        constexpr const char* kRoomPlusHelp =
            "WHAT IT IS\nHow far the part may move in the PLUS direction of each arrow before it stops."
            BPT_AXES
            "X (red): toward the other side.\n"
            "Y (green): forward, away from the body.\n"
            "Z (blue): UP (how high it bounces when you jump or land).\n\n"
            "HIGHER: more room that way.  LOWER: stops sooner that way.\n\n"
            "EXAMPLE: Z 0.5 = bounces up only half as high.";
        constexpr const char* kTiltMinusHelp =
            "WHAT IT IS\nHow far the part may TURN in the minus direction around each arrow. Turning around an arrow "
            "means spinning like a wheel on that arrow as its axle."
            BPT_AXES
            "X (red axle): tips forward/backward (nodding).\n"
            "Y (green axle): tips toward one side (rolling).\n"
            "Z (blue axle): swings left/right (turning, like shaking 'no').\n\n"
            "HIGHER: tips further that way.  LOWER: stays more upright.\n\n"
            "EXAMPLE: X 2 = tips forward/back more when running.";
        constexpr const char* kTiltPlusHelp =
            "WHAT IT IS\nHow far the part may TURN in the plus direction around each arrow."
            BPT_AXES
            "X (red axle): tips forward/backward (the other way).\n"
            "Y (green axle): tips toward the other side.\n"
            "Z (blue axle): swings to the other side.\n\n"
            "HIGHER: tips further.  LOWER: stays more upright.";
        constexpr const char* kStiffHelp =
            "WHAT IT IS\nThe spring strength along each arrow (Firmness, one direction at a time). "
            "It pulls the part back to its resting place."
            BPT_AXES
            "X (red): how firmly it's held side to side.\n"
            "Y (green): how firmly it's held front/back.\n"
            "Z (blue): how firmly it's held UP. Lower Z = gravity pulls it down further.\n\n"
            "HIGHER: holds its place that way.  LOWER: gives way that way.\n\n"
            "EXAMPLE: X 1, Y 1, Z 0.2 = drops down a lot under gravity, but sways sideways the same as before.";
        constexpr const char* kTiltStiffHelp =
            "WHAT IT IS\nHow strongly it is turned back to its original angle, around each arrow."
            BPT_AXES
            "X (red axle): resists tipping forward/back.\n"
            "Y (green axle): resists tipping to the sides.\n"
            "Z (blue axle): resists swinging left/right.\n\n"
            "HIGHER: keeps pointing the way it was modeled.  LOWER: tips and droops more easily.\n\n"
            "EXAMPLE: lower X if the part drops but keeps pointing straight forward unnaturally.";
        constexpr const char* kSpringDampHelp =
            "WHAT IT IS\nHow quickly movement along each arrow settles (Calm, one direction at a time)."
            BPT_AXES
            "X (red): side-to-side sway.\n"
            "Y (green): front/back sway.\n"
            "Z (blue): up/down bounce.\n\n"
            "HIGHER: that movement stops sooner.  LOWER: keeps going longer.\n\n"
            "EXAMPLE: Z 2 = up/down bounce dies quickly, side sway stays lively.";
        constexpr const char* kTiltDampHelp =
            "WHAT IT IS\nHow quickly turning/rocking around each arrow settles."
            BPT_AXES
            "X (red axle): forward/back rocking.\n"
            "Y (green axle): side rocking.\n"
            "Z (blue axle): left/right swinging.\n\n"
            "HIGHER: stops rocking sooner.  LOWER: rocks longer.";
        constexpr const char* kRestOffsetHelp =
            "WHAT IT IS\nMoves where the part rests, in game units (1 unit = about 1.4 cm). It's fixed to the body like Sag, "
            "so it doesn't care how you are lying."
            BPT_AXES
            "X (red): minus = one side, plus = other side.\n"
            "Y (green): minus = back into the body, plus = further forward.\n"
            "Z (blue): minus = rests LOWER, plus = rests higher.\n\n"
            "EXAMPLE: X 0, Y 0.5, Z -1.5 = sits a bit further forward and about 2 cm lower.";
        constexpr const char* kRestAngleHelp =
            "WHAT IT IS\nTurns the resting position, in radians (0.1 = about 6 degrees)."
            BPT_AXES
            "X (red axle): points more down (one sign) or more up (other sign).\n"
            "Y (green axle): tilts toward one side.\n"
            "Z (blue axle): turns to point more outward or inward.\n\n"
            "EXAMPLE: X +0.15 = points a little more down (if it goes up instead, use -0.15).";
        constexpr const char* kLinBounceHelp =
            "WHAT IT IS\nHow much it rebounds when it hits its movement limit, per arrow."
            BPT_AXES
            "X (red): rebound at the side limits.\n"
            "Y (green): rebound at the front/back limits.\n"
            "Z (blue): rebound at the top and bottom limits.\n\n"
            "HIGHER: springs back off the limit.  LOWER: soft stop.\n\n"
            "EXAMPLE: Z 0.3 = no 'boing' when it reaches the bottom.";
        constexpr const char* kAngBounceHelp =
            "WHAT IT IS\nHow much it rebounds when it reaches its tilt limit, around each arrow."
            BPT_AXES
            "X: forward/back tilt limit.  Y: side tilt limit.  Z: left/right swing limit.\n\n"
            "HIGHER: springs back.  LOWER: soft stop.";
        constexpr const char* kInertiaHelp =
            "WHAT IT IS\nHow hard it is to start or stop the part turning, around each arrow (resistance to rotation)."
            BPT_AXES
            "X (red axle): forward/back tipping.\n"
            "Y (green axle): side tipping.\n"
            "Z (blue axle): left/right swinging.\n\n"
            "HIGHER: turns slowly and steadily, like something heavy.  LOWER: twists and flicks quickly.\n\n"
            "EXAMPLE: all three at 2 = smoother, slower rocking when you turn around.";
        constexpr const char* kComHelp =
            "WHAT IT IS\nMoves the bone's balance point (center of mass), in game units. Like moving the weight on a pendulum."
            BPT_AXES
            "X (red): moves the weight to one side - it leans and swings more that way.\n"
            "Y (green): plus = weight further out front: swings and droops more when tipped. Minus = steadier.\n"
            "Z (blue): minus = weight sits lower in the part: hangs and sways more naturally.\n\n"
            "EXAMPLE: X 0, Y 0.5, Z -1 = heavier, more natural swing.";
        constexpr const char* kFrictionHelp =
            "WHAT IT IS\nHow much it grips instead of sliding when it touches something (arm, other body, clothes). One number, no direction.\n\n"
            "HIGHER: sticks and drags along.  LOWER: slides off easily.";
        constexpr const char* kRollingHelp =
            "WHAT IT IS\nResistance to rolling along a surface it touches. One number.\n\n"
            "HIGHER: doesn't roll, stays put.  LOWER: rolls over surfaces more easily.";
        constexpr const char* kMarginHelp =
            "WHAT IT IS\nAn invisible cushion around this part's collision. One number.\n\n"
            "HIGHER: touches things sooner, sinks into arms and bodies less (can look like it floats a bit).\n"
            "LOWER: closer contact, may sink in more.\n\n"
            "EXAMPLE: 3 = hands rest on the surface instead of sinking in.";
#undef BPT_AXES

        // size
        constexpr Help kSizeHelp{ "Real size",
            "WHAT IT IS\n"
            "Measures how big each part really is, from the actual body mesh in game (BodySlide preset + RaceMenu "
            "morphs + weight slider together), and makes bigger parts heavier.\n\n"
            "In real life gravity pulls everything the same. Bigger parts drop more because they are heavier "
            "while the tissue holding them is about the same. This copies exactly that: it raises Weight with "
            "the size, and gives a bit more movement room so big parts don't hit their limits.\n\n"
            "EXAMPLE: twice the volume of 'normal' = twice the weight: sits lower, swings slower.\n"
            "Smaller than normal = lighter and perkier." };
        constexpr Help kEffectHelp{ "Size effect",
            "WHAT IT IS\n"
            "How strongly size changes the weight.\n\n"
            "1.0 = physically real: twice the volume = twice the weight.\n"
            "HIGHER: size matters even more (exaggerated).\n"
            "LOWER: size matters less. 0 = size has no effect.\n\n"
            "EXAMPLE: 0.5 = twice the volume gives about 1.4x the weight." };
        constexpr Help kNormalHelp{ "Normal size",
            "WHAT IT IS\n"
            "The size that counts as x1. Everything is compared to it.\n\n"
            "Press the button when your character has a body shape you'd call 'average'. "
            "Bigger than that becomes heavier, smaller becomes lighter. NPCs are compared to the same normal, "
            "so a bigger NPC gets more weight than a smaller one.\n\n"
            "The first time it's set automatically to your shape at that moment." };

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

        // ---------------- your own slider limits (right-click a slider) ----------------
        std::string RangeKey(const char* a_id)
        {
            std::string key(a_id);
            while (key.starts_with("#")) {
                key.erase(0, 1);
            }
            return key;
        }

        // the slider's min/max: yours if you set one, otherwise the default
        std::pair<float, float> GetRange(const std::string& a_key, float a_min, float a_max)
        {
            const auto& ranges = Settings::Get().ranges;
            if (auto it = ranges.find(a_key); it != ranges.end()) {
                return it->second;
            }
            return { a_min, a_max };
        }

        // the right-click popup on a slider
        void RangeMenu(const std::string& a_key, const char* a_label, float a_defMin, float a_defMax, int a_flags)
        {
            static std::string editing;
            static float       lo = 0.0f, hi = 1.0f;
            static bool        mirror = false;

            const std::string popupId = "range##" + a_key;
            if (!BeginPopupContextItem(popupId.c_str(), 1)) {
                return;
            }
            auto&      settings = Settings::Get();
            const bool logarithmic = (a_flags & ImGuiSliderFlags_Logarithmic) != 0;
            const bool canMirror = a_defMin < 0.0f;
            if (editing != a_key) {
                editing = a_key;
                const auto r = GetRange(a_key, a_defMin, a_defMax);
                lo = r.first;
                hi = r.second;
                mirror = canMirror && std::abs(lo + hi) < 1e-4f;
            }

            TextColored(kYellow, "Slider range: %s", a_label);
            TextDisabled("Default: %.3g to %.3g", a_defMin, a_defMax);
            if (canMirror) {
                Checkbox("Same both ways (min = -max)", &mirror);
            }
            SetNextItemWidth(GetFontSize() * 8.0f);
            BeginDisabled(mirror);
            InputFloat("Min", &lo, 0.0f, 0.0f, "%.3f", 0);
            EndDisabled();
            SetNextItemWidth(GetFontSize() * 8.0f);
            InputFloat("Max", &hi, 0.0f, 0.0f, "%.3f", 0);
            if (mirror) {
                lo = -std::abs(hi);
                hi = std::abs(hi);
            }

            bool valid = hi > lo;
            if (logarithmic && lo <= 0.0f) {
                valid = false;
                TextColored(kRed, "%s", "This slider multiplies: Min must be above 0 (e.g. 0.01).");
            } else if (!valid) {
                TextColored(kRed, "%s", "Max must be bigger than Min.");
            }

            BeginDisabled(!valid);
            if (Button("Use")) {
                settings.ranges[a_key] = { lo, hi };
                settings.Save();
                editing.clear();
                CloseCurrentPopup();
            }
            EndDisabled();
            SameLine();
            if (Button("Default")) {
                settings.ranges.erase(a_key);
                settings.Save();
                editing.clear();
                CloseCurrentPopup();
            }
            SameLine();
            if (Button("Cancel")) {
                editing.clear();
                CloseCurrentPopup();
            }
            EndPopup();
        }

        void SliderRow(const char* a_id, const Help& a_help, float* a_value, float a_min, float a_max, const char* a_format, int a_flags)
        {
            const auto key = RangeKey(a_id);
            const auto [lo, hi] = GetRange(key, a_min, a_max);
            Label(a_help.label, 8.0f);
            SliderFloat(a_id, a_value, lo, hi, a_format, a_flags);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            RangeMenu(key, a_help.label, a_min, a_max, a_flags);
            HelpMarker(a_help.label, a_help.text);
        }

        // label | X Y Z sliders | (?)
        void AxisRow(const char* a_id, const char* a_label, const char* a_help, Axis3& a_value, float a_min, float a_max, const char* a_format, int a_flags)
        {
            const auto key = RangeKey(a_id);
            const auto [lo, hi] = GetRange(key, a_min, a_max);
            Label(a_label, 12.0f);
            float v[3] = { a_value.x, a_value.y, a_value.z };
            if (SliderFloat3(a_id, v, lo, hi, a_format, a_flags)) {
                a_value = Axis3{ v[0], v[1], v[2] };
            }
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            RangeMenu(key, a_label, a_min, a_max, a_flags);
            HelpMarker(a_label, a_help);
        }

        void OneRow(const char* a_id, const char* a_label, const char* a_help, float& a_value, float a_min, float a_max, const char* a_format, int a_flags)
        {
            const auto key = RangeKey(a_id);
            const auto [lo, hi] = GetRange(key, a_min, a_max);
            Label(a_label, 12.0f);
            SliderFloat(a_id, &a_value, lo, hi, a_format, a_flags);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            RangeMenu(key, a_label, a_min, a_max, a_flags);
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
            const bool back = is(Part::Butt);  // the butt is drawn from behind so it isn't hidden

            circle(c, 30, 16, kBodyBase);                         // head
            rect(c - 6, 44, c + 6, 56, kBodyBase, 2);             // neck
            rect(c - 44, 60, c - 33, 150, kBodyBase, 5);          // arms
            rect(c + 33, 60, c + 44, 150, kBodyBase, 5);
            rect(c - 30, 54, c + 30, 150, kBodyBase, 10);         // torso
            rect(c - 34, 146, c + 34, 180, kBodyBase, 8);         // hips
            rect(c - 30, 180, c - 6, 290, col(Part::Legs), 8);    // legs
            rect(c + 6, 180, c + 30, 290, col(Part::Legs), 8);

            if (back) {
                Draw::AddLine(list, pos(c, 60), pos(c, 150), kBodyBack, 2.0f);   // spine
                circle(c - 15, 168, 17, kHighlight);                              // butt, in front in this view
                circle(c + 15, 168, 17, kHighlight);
                Draw::AddLine(list, pos(c, 156), pos(c, 184), kBodyBase, 2.0f);  // the cleft between
            } else {
                circle(c - 14, 84, 13, col(Part::Breasts));       // breasts
                circle(c + 14, 84, 13, col(Part::Breasts));
                ellipse(c, 124, 17, 14, col(Part::Belly));        // belly
                circle(c, 183, 5, col(Part::Genitals));           // genitals
            }

            Draw::AddText(list, pos(8, 6), kLabel, back ? "BACK" : "FRONT", nullptr);
            const char* caption = back ? "Butt (seen from behind)" : (is(Part::Other) ? "Other bones" : PartName(a_part));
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

            TextWrapped("%s", "Every SMP setting, one direction at a time. The three numbers in a row are X, Y and Z. "
                              "x1 (or 0 for offsets) = exactly as the file has it. Hover (?) for what each number does.");
            TextColored(ImVec4{ 1.0f, 0.35f, 0.35f, 1.0f }, "%s", "X = red arrow");
            SameLine();
            TextColored(ImVec4{ 0.4f, 0.9f, 0.4f, 1.0f }, "%s", "Y = green arrow");
            SameLine();
            TextColored(ImVec4{ 0.45f, 0.65f, 1.0f, 1.0f }, "%s", "Z = blue arrow");
            SameLine();
            TextDisabled("%s", "(drawn on your character)");
            HelpMarker("The arrows", "With 'Show on my body' on (Settings tab), each physics bone of this part gets a dot on your real "
                                     "character, and while Advanced is open, three arrows: red = X, green = Y, blue = Z. They show the "
                                     "exact directions these numbers use on YOUR body.\n\n"
                                     "On 3BA they usually point: X sideways, Y forward, Z up. Other bodies can differ - trust the arrows.\n\n"
                                     "Moving numbers (room, stiffness, offset...) work ALONG an arrow. Turning numbers (tilt...) work AROUND "
                                     "an arrow, like a wheel spinning on it as its axle.");

            SeparatorText("Movement room");
            AxisRow("##lower", "Room - (down/back/left)", kRoomMinusHelp, a.lowerLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##upper", "Room + (up/fwd/right)", kRoomPlusHelp, a.upperLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##angLower", "Tilt room -", kTiltMinusHelp, a.angLowerLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##angUpper", "Tilt room +", kTiltPlusHelp, a.angUpperLimit, 0.05f, 6.0f, mulFmt, kLog);

            SeparatorText("Spring strength");
            AxisRow("##stiff", "Stiffness", kStiffHelp, a.stiffness, 0.01f, 10.0f, mulFmt, kLog);
            AxisRow("##angStiff", "Tilt stiffness", kTiltStiffHelp, a.angStiffness, 0.01f, 10.0f, mulFmt, kLog);

            SeparatorText("Settling");
            AxisRow("##springDamp", "Spring damping", kSpringDampHelp, a.springDamping, 0.05f, 10.0f, mulFmt, kLog);
            AxisRow("##angDamp", "Tilt damping", kTiltDampHelp, a.angSpringDamping, 0.05f, 10.0f, mulFmt, kLog);

            SeparatorText("Resting position");
            AxisRow("##restOffset", "Rest offset", kRestOffsetHelp, a.restOffset, -10.0f, 10.0f, "%+.2f", ImGuiSliderFlags_AlwaysClamp);
            AxisRow("##restAngle", "Rest tilt", kRestAngleHelp, a.restAngle, -1.0f, 1.0f, "%+.2f", ImGuiSliderFlags_AlwaysClamp);

            SeparatorText("Bounce at limits");
            AxisRow("##linBounce", "Bounce", kLinBounceHelp, a.linBounce, 0.0f, 4.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);
            AxisRow("##angBounce", "Tilt bounce", kAngBounceHelp, a.angBounce, 0.0f, 4.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);

            SeparatorText("Bone");
            AxisRow("##inertia", "Inertia", kInertiaHelp, a.inertia, 0.05f, 10.0f, mulFmt, kLog);
            AxisRow("##com", "Center of mass", kComHelp, a.comOffset, -5.0f, 5.0f, "%+.2f", ImGuiSliderFlags_AlwaysClamp);
            OneRow("##friction", "Friction", kFrictionHelp, a.friction, 0.0f, 5.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);
            OneRow("##rolling", "Rolling friction", kRollingHelp, a.rollingFriction, 0.0f, 5.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);
            OneRow("##margin", "Collision padding", kMarginHelp, a.marginMultiplier, 0.0f, 10.0f, mulFmt, ImGuiSliderFlags_AlwaysClamp);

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
            HelpMarker("Let it hang axis", "WHAT IT IS\nWhich direction is 'down' for these bones, so Let it hang softens the right one.\n\n"
                                                         "For 3BA it's Z. If Let it hang makes the part swing sideways or forward instead of dropping, try Y, then X.");

            Spacing();
            if (SmallButton("Reset advanced")) {
                a = Advanced{};
                t.hangAxis = 2;
                g_changed = true;
            }
        }

        // ---------------- one SMP body part tab ----------------
        void PartTab(Part a_part, const PhysicsXml::PartInfo& a_info, const Tuner::Snapshot& a_snap)
        {
            auto& t = g_working.parts[static_cast<int>(a_part)];
            g_overlayPart = static_cast<int>(a_part);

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

                // what this part has in YOUR file, so it's clear which sliders can do anything
                {
                    std::string kinds;
                    auto add = [&](int a_count, const char* a_name) {
                        if (a_count > 0) {
                            kinds += std::format("{}{} {}", kinds.empty() ? "" : ", ", a_count, a_name);
                        }
                    };
                    add(a_info.genericSprings, "standard");
                    add(a_info.stiffSprings, "rubber-band");
                    add(a_info.coneSprings, "joint");
                    TextDisabled("In your file: %d moving bones, %d springs%s%s%s", a_info.bones, a_info.springs,
                        kinds.empty() ? "" : " (", kinds.c_str(), kinds.empty() ? "" : ")");
                    HelpMarker("What works for this part",
                        "Every slider changes something in your physics file. Which ones can, depends on what the file uses for this part:\n\n"
                        "MOVING BONES: Weight, Gravity, Calm, Bounce, Real size and the bone rows in Advanced.\n"
                        "STANDARD springs (generic): every slider.\n"
                        "RUBBER-BAND springs (stiffspring - keep a distance): Firmness, Calm, Range, Let it hang.\n"
                        "JOINT springs (cone-twist - angle limits only): Range, Let it hang, Firmness (how soft the limit is) and the Tilt room rows.\n\n"
                        "Open 'What changed' at the top after a change to see exactly what was edited.");
                    if (a_info.springs == 0) {
                        TextColored(kYellow, "%s", "No springs for this part: only Weight, Gravity, Calm, Bounce and Real size can change it.");
                    } else if (a_info.genericSprings == 0) {
                        TextColored(kYellow, "%s", "No standard springs here: Sag, Bounce limits and some Advanced rows have nothing to change.");
                    }
                }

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
                const auto [gLo, gHi] = GetRange("gravity", 0.0f, 5.0f);
                if (SliderFloat("##gravity", &shown, gLo, gHi, gravityFormat.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
                    if (t.customGravity) {
                        t.gravity = shown;
                    }
                }
                if (IsItemDeactivatedAfterEdit()) {
                    g_changed = true;
                }
                EndDisabled();
                RangeMenu("gravity", kGravityHelp.label, 0.0f, 5.0f, ImGuiSliderFlags_AlwaysClamp);
                HelpMarker(kGravityHelp.label, kGravityHelp.text);

                SliderRow("##hang", kHangHelp, &t.hang, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderRow("##weight", kWeightHelp, &t.weight, 0.1f, 10.0f, "x%.2f", kLog);
                SliderRow("##sag", kSagHelp, &t.sag, 0.0f, 3.0f, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderRow("##calm", kCalmHelp, &t.calm, 0.1f, 10.0f, "x%.2f", kLog);
                SliderRow("##firmness", kFirmHelp, &t.firmness, 0.01f, 10.0f, "x%.2f", kLog);
                SliderRow("##range", kRangeHelp, &t.range, 0.1f, 6.0f, "x%.2f", kLog);
                SliderRow("##bounce", kBounceHelp, &t.bounce, 0.0f, 4.0f, "x%.2f", ImGuiSliderFlags_AlwaysClamp);

                if (g_working.size.enabled && a_snap.hasMeasured && a_snap.measured[static_cast<int>(a_part)] > 0.0) {
                    const int idx = static_cast<int>(a_part);
                    TextDisabled("Real size: x%.2f of normal -> weight x%.2f, room x%.2f (Size tab)",
                        a_snap.scale.ratio[idx], a_snap.scale.mass[idx], a_snap.scale.room[idx]);
                }

                Spacing();
                if (SmallButton("Reset this part")) {
                    t = PartTune{};
                    g_changed = true;
                }

                Spacing();
                if (CollapsingHeader("Advanced - every SMP setting", 0)) {
                    g_overlayAxes = true;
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
        // ---------------- collision tab ----------------
        bool SameTag(const std::string& a, const std::string& b)
        {
            return a.size() == b.size() && std::ranges::equal(a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
        }

        bool HasTag(const std::vector<std::string>& a_list, const std::string& a_tag)
        {
            return std::ranges::any_of(a_list, [&](const std::string& t) { return SameTag(t, a_tag); });
        }

        std::string Trim(std::string a_text)
        {
            const auto first = a_text.find_first_not_of(" \t");
            if (first == std::string::npos) {
                return {};
            }
            return a_text.substr(first, a_text.find_last_not_of(" \t") - first + 1);
        }

        std::string LowerCopy(std::string a_text)
        {
            std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        // A short explanation for a collision tag. Tag names are chosen by each mod's author,
        // so for unknown ones this says what they usually are, not what they certainly are.
        std::string TagInfo(const std::string& a_tag)
        {
            const auto t = LowerCopy(a_tag);
            if (t == "body") return "The BODY mesh itself (3BA/CBBE). Many hair and clothing mods also use 'body' for their own invisible stand-in body.";
            if (t == "lbreast" || t == "rbreast") return "3BA's left/right breast collision.";
            if (t == "belly") return "3BA's belly collision.";
            if (t == "labia") return "3BA's genital collision.";
            if (t.starts_with("virtual")) {
                return "A VIRTUAL (proxy) " + a_tag.substr(7) + ": an invisible, simplified stand-in mesh that hair and clothing mods ship, "
                       "so their physics can bump into that body part cheaply. It is NOT your real body - just a helper shape that "
                       "travels with the item. It only exists while you wear such an item.";
            }
            if (t.starts_with("male")) return "Used by male bodies (SOS, HIMBO...) and items made for them.";
            if (t.starts_with("3bca")) return "A tag some items made for 3BA use for their collision pieces. The part after '_' is the item author's own naming.";
            if (t == "skirt" || t == "cloth" || t == "dress" || t == "cape" || t == "cloak") return "Clothing pieces (skirts, dresses, capes) from SMP outfits.";
            if (t == "hair" || t == "hairs") return "SMP hair.";
            if (t == "ground" || t == "floor") return "The floor.";
            if (t == "vbd" || t == "vbody" || t == "vb") return "Most likely a 'virtual body' stand-in from an item (an invisible helper shape, see Virtual tags).";
            if (t == "bd") return "Most likely 'body' in an item author's short naming.";
            if (t == "hd") return "Most likely 'head' in an item author's short naming.";
            return "A name another mod's author gave their hair, clothing or accessory pieces. Your physics file lists it so the body "
                   "stays out of that item's way (such items bring their own collision). The letters have no fixed meaning - it "
                   "depends on the item. It does NOTHING unless you wear an item that uses this tag.";
        }

        // Does shape a let shape b touch it (looking only at a's own rules, with your changes)?
        bool Lets(const PhysicsXml::ShapeInfo& a_a, const ShapeTune& a_tuneA, const PhysicsXml::ShapeInfo& a_b)
        {
            if (!a_a.canCollideTags.empty()) {
                return std::ranges::any_of(a_b.tags, [&](const std::string& t) { return HasTag(a_a.canCollideTags, t); });
            }
            for (const auto& t : a_b.tags) {
                const bool listed = HasTag(a_a.noCollideTags, t) && !HasTag(a_tuneA.allowTags, t);
                if (listed || HasTag(a_tuneA.blockTags, t)) {
                    return false;
                }
            }
            return true;
        }

        ShapeTune TuneOf(const std::string& a_name)
        {
            const auto it = g_working.shapes.find(a_name);
            return it != g_working.shapes.end() ? it->second : ShapeTune{};
        }

        void StoreTune(const std::string& a_name, const ShapeTune& a_tune)
        {
            if (a_tune == ShapeTune{}) {
                g_working.shapes.erase(a_name);
            } else {
                g_working.shapes[a_name] = a_tune;
            }
        }

        // make a let b touch it (true) or not (false)
        void SetLets(const PhysicsXml::ShapeInfo& a_a, const PhysicsXml::ShapeInfo& a_b, bool a_on)
        {
            auto tune = TuneOf(a_a.name);
            for (const auto& t : a_b.tags) {
                if (a_on) {
                    std::erase_if(tune.blockTags, [&](const std::string& x) { return SameTag(x, t); });
                    if (HasTag(a_a.noCollideTags, t) && !HasTag(tune.allowTags, t)) {
                        tune.allowTags.push_back(t);
                    }
                } else {
                    std::erase_if(tune.allowTags, [&](const std::string& x) { return SameTag(x, t); });
                    if (!HasTag(a_a.noCollideTags, t) && !HasTag(tune.blockTags, t)) {
                        tune.blockTags.push_back(t);
                    }
                }
            }
            StoreTune(a_a.name, tune);
        }

        std::string PartsText(const BodySize::ShapeReport& a_report)
        {
            std::string text;
            for (int i = 0; i < kPartCount; ++i) {
                if (a_report.parts[i]) {
                    text += (text.empty() ? "" : ", ") + std::string(PartName(static_cast<Part>(i)));
                }
            }
            return text;
        }

        // checkboxes laid out like words in a paragraph
        class Flow
        {
        public:
            Flow()
            {
                ImVec2 avail{};
                GetContentRegionAvail(&avail);
                _width = avail.x;
                _spacing = GetFontSize() * 0.8f;
            }
            void Next(const char* a_label)
            {
                ImVec2 size{};
                CalcTextSize(&size, a_label, nullptr, true, -1.0f);
                const float w = GetFrameHeight() + GetFontSize() * 0.4f + size.x;
                if (_used > 0.0f && _used + _spacing + w <= _width) {
                    SameLine(0.0f, _spacing);
                    _used += _spacing + w;
                } else {
                    _used = w;
                }
            }

        private:
            float _width = 0, _spacing = 0, _used = 0;
        };

        void CollisionTab(const PhysicsXml::File& a_file, const Tuner::Snapshot& a_snap)
        {
            // your file's shapes + the collision meshes you added yourself
            std::vector<PhysicsXml::ShapeInfo> shapes = a_file.shapes;
            std::vector<std::string>           extraNames;
            for (const auto& extra : g_working.extraShapes) {
                if (std::ranges::any_of(a_file.shapes, [&](const auto& s2) { return SameTag(s2.name, extra.mesh); })) {
                    continue;
                }
                PhysicsXml::ShapeInfo info;
                info.name = extra.mesh;
                info.kind = extra.perVertex ? "per-vertex-shape" : "per-triangle-shape";
                info.tags = { extra.mesh };
                info.margin = extra.margin;
                info.penetration = extra.penetration;
                shapes.push_back(std::move(info));
                extraNames.push_back(extra.mesh);
            }
            auto isExtra = [&](const std::string& a_name) { return std::ranges::any_of(extraNames, [&](const auto& n) { return SameTag(n, a_name); }); };

            static bool askedOnce = false;
            if (!askedOnce) {
                askedOnce = true;
                Tuner::InspectShapes(extraNames);
            }

            TextWrapped("%s",
                "Every collision SHAPE is a whole mesh with an invisible collision skin and one or more name TAGS. When two shapes "
                "touch, SMP pushes the MOVING one away. Rules (straight from FSMP):");
            BulletText("%s", "Both shapes must allow each other. If either ignores the other's tag, they pass through.");
            BulletText("%s", "A shape never collides with itself. Body parts inside the same mesh can't push each other.");
            BulletText("%s", "Two fixed shapes (nothing in them moves by physics) never collide.");
            BulletText("%s", "Only moving (physics) bones get pushed. Your real body never gets dented.");

            // ---------------- what each shape is ----------------
            SeparatorText("Shapes in your physics file");
            if (SmallButton("Check my character again")) {
                Tuner::InspectShapes(extraNames);
            }
            SetItemTooltip("%s", "Looks at your character's meshes to see what each shape really contains (after equipping or RaceMenu, check again).");
            if (BeginTable("##shapes", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                TableSetupColumn("Shape (mesh)");
                TableSetupColumn("Its tags");
                TableSetupColumn("On your character");
                TableHeadersRow();
                for (std::size_t i = 0; i < shapes.size(); ++i) {
                    const auto& shape = shapes[i];
                    TableNextRow();
                    TableNextColumn();
                    Text("%s", shape.name.c_str());
                    if (shape.shared != "public") {
                        SameLine();
                        TextDisabled("(%s)", shape.shared.c_str());
                        SetItemTooltip("%s", shape.shared == "private"  ? "private: only touches shapes from this same physics file." :
                                             shape.shared == "internal" ? "internal: only touches things on the same character." :
                                             shape.shared == "external" ? "external: only touches OTHER characters, never your own things." :
                                                                          "Unknown sharing mode; FSMP treats it as public.");
                    }
                    TableNextColumn();
                    std::string tags;
                    for (const auto& t : shape.tags) {
                        tags += (tags.empty() ? "" : ", ") + t;
                    }
                    Text("%s", tags.empty() ? "(none)" : tags.c_str());
                    TableNextColumn();
                    const BodySize::ShapeReport* report = nullptr;
                    for (const auto& r : a_snap.shapeReports) {
                        if (SameTag(r.name, shape.name)) {
                            report = &r;
                        }
                    }
                    if (!a_snap.shapesInspected || !report) {
                        TextDisabled("%s", "checking...");
                    } else if (!report->found) {
                        TextDisabled("%s", "not on you now");
                        SetItemTooltip("%s", "No mesh with this name is on your character right now: a hidden helper mesh, or it belongs to an item you don't wear.");
                    } else if (!report->moves) {
                        Text("%s", "fixed (follows your skeleton)");
                        SetItemTooltip("%s", "Nothing in this mesh moves by physics. It pushes moving things away, but is never pushed itself.");
                    } else {
                        TextColored(kGreen, "moves: %s", PartsText(*report).c_str());
                        SetItemTooltip("%s", "This mesh contains these physics parts. They can push or be pushed by OTHER shapes - but never by this same shape.");
                    }
                }
                EndTable();
            }

            // ---------------- the important warning ----------------
            for (const auto& r : a_snap.shapeReports) {
                if (r.found && r.moves && r.vertices > 3000) {
                    TextColored(kYellow, "'%s' is a big mesh (%u points) that contains %s - most likely your whole body. "
                                         "Those parts can't collide with the rest of that same mesh.",
                        r.name.c_str(), r.vertices, PartsText(r).c_str());
                    HelpMarker("Why", "SMP collides one shape with ANOTHER shape. When the breasts are part of the same body mesh as the chest, "
                                      "there is no second shape for them to rest on. To make them sit ON the body you need a separate "
                                      "collision mesh for the torso (a 'virtual body' proxy), which has to be added to the body's .nif "
                                      "in Outfit Studio - this tool can't create meshes. What you CAN do here: let them collide with other "
                                      "shapes (other characters, clothing, hair, virtual bodies) using the grid below.");
                }
            }

            // ---------------- your own collision meshes ----------------
            SeparatorText("Add your own collision mesh");
            TextWrapped("%s", "Made an invisible collision mesh in Outfit Studio (for example 'VirtualTorso')? Type its exact mesh name "
                              "and press Add. The tuner writes it into the physics file for you. See the guide 'Collision proxy - simple guide'.");
            if (!a_snap.physicsModel.empty()) {
                Text("%s", "Put the mesh inside this file:");
                SameLine();
                TextColored(kYellow, "meshes\\%s", a_snap.physicsModel.c_str());
                SetItemTooltip("Item: %s\nFSMP only finds collision meshes that are inside the same .nif the physics file belongs to.",
                    a_snap.physicsItem.empty() ? "(unknown)" : a_snap.physicsItem.c_str());
            }
            {
                static char meshName[64] = "VirtualTorso";
                SetNextItemWidth(GetFontSize() * 12.0f);
                InputText("##newMesh", meshName, sizeof(meshName), 0, nullptr, nullptr);
                SameLine();
                const std::string name = Trim(std::string(meshName));
                const bool taken = std::ranges::any_of(shapes, [&](const auto& s2) { return SameTag(s2.name, name); });
                BeginDisabled(name.empty() || taken);
                if (Button("Add")) {
                    g_working.extraShapes.push_back({ name });
                    g_changed = true;
                    extraNames.push_back(name);
                    Tuner::InspectShapes(extraNames);
                }
                EndDisabled();
                if (taken && !name.empty()) {
                    SameLine();
                    TextDisabled("%s", "already a shape");
                }
                HelpMarker("Mesh name", "The name of the mesh (shape) exactly as it appears in Outfit Studio's mesh list or NifSkope. "
                                        "Capital letters matter. It also becomes the mesh's collision tag, so it shows up in the grid below.");
            }

            // ---------------- who touches whom ----------------
            if (shapes.size() >= 2) {
                SeparatorText("Who touches whom");
                TextWrapped("%s", "Tick a box to make two shapes collide, untick to let them pass through. It changes both shapes' rules at once.");
                const int n = static_cast<int>(shapes.size());
                if (BeginTable("##touch", n + 1, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX)) {
                    TableSetupColumn("");
                    for (const auto& shape : shapes) {
                        TableSetupColumn(shape.name.c_str());
                    }
                    TableHeadersRow();
                    for (int i = 0; i < n; ++i) {
                        TableNextRow();
                        TableNextColumn();
                        Text("%s", shapes[i].name.c_str());
                        for (int j = 0; j < n; ++j) {
                            TableNextColumn();
                            PushID(i * 1000 + j);
                            if (i == j) {
                                TextDisabled("%s", "  -");
                                SetItemTooltip("%s", "A shape never collides with itself.");
                            } else {
                                const auto tuneI = TuneOf(shapes[i].name);
                                const auto tuneJ = TuneOf(shapes[j].name);
                                bool on = Lets(shapes[i], tuneI, shapes[j]) && Lets(shapes[j], tuneJ, shapes[i]);
                                const bool whitelist = !shapes[i].canCollideTags.empty() || !shapes[j].canCollideTags.empty();
                                BeginDisabled(whitelist);
                                if (Checkbox("##pair", &on)) {
                                    SetLets(shapes[i], shapes[j], on);
                                    SetLets(shapes[j], shapes[i], on);
                                    g_changed = true;
                                }
                                EndDisabled();
                                SetItemTooltip("%s", whitelist ? "One of these shapes uses an 'only collide with' list; change it in the file itself." :
                                                     (on ? "These two collide. Untick to let them pass through." : "These pass through each other. Tick to make them collide."));
                            }
                            PopID();
                        }
                    }
                    EndTable();
                }
                TextDisabled("%s", "If a pair starts shaking after you tick it, raise 'Sink-in allowed' on those shapes, or untick it again.");
            }

            // ---------------- each shape ----------------
            SeparatorText("Each shape");
            for (const auto& shape : shapes) {
                PushID(shape.name.c_str());
                auto tune = TuneOf(shape.name);
                const bool extra = isExtra(shape.name);
                std::string header = extra ? std::format("{}  (added by you)", shape.name)
                                           : std::format("{}  ({})", shape.name, shape.tags.empty() ? std::string("no tag") : shape.tags.front());
                if (extra && CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    auto it = std::ranges::find_if(g_working.extraShapes, [&](const ExtraShape& e) { return SameTag(e.mesh, shape.name); });
                    if (it != g_working.extraShapes.end()) {
                        const BodySize::ShapeReport* report = nullptr;
                        for (const auto& r : a_snap.shapeReports) {
                            if (SameTag(r.name, shape.name)) {
                                report = &r;
                            }
                        }
                        if (report && !report->found) {
                            TextColored(kRed, "%s", "Not found on your character. Check the exact name, that it's inside the .nif shown above, and that you rebuilt in BodySlide.");
                        } else if (report && report->moves) {
                            TextColored(kRed, "It still has weights on moving bones (%s). Remove those bones from it in Outfit Studio - "
                                              "a collision mesh must not move by itself.", PartsText(*report).c_str());
                        } else if (report) {
                            TextColored(kGreen, "%s", "Found on your character and fixed to the skeleton. Good.");
                        }

                        int kind = it->perVertex ? 1 : 0;
                        bool kindChanged = RadioButton("Triangles (precise)", &kind, 0);
                        SameLine();
                        kindChanged |= RadioButton("Points (cheaper)", &kind, 1);
                        if (kindChanged) {
                            it->perVertex = kind == 1;
                            g_changed = true;
                        }
                        HelpMarker("Triangles or points", "TRIANGLES: the whole surface collides - best for a body/torso proxy.\n"
                                                          "POINTS: only its corners collide - cheaper, fine for small or very dense meshes.");
                        Label("Padding", 8.0f);
                        SliderFloat("##xmargin", &it->margin, 0.0f, 3.0f, "%.2f units", ImGuiSliderFlags_AlwaysClamp);
                        if (IsItemDeactivatedAfterEdit()) {
                            g_changed = true;
                        }
                        HelpMarker("Padding", "WHAT IT IS\nAn invisible cushion around your mesh, in game units (1 = about 1.4 cm).\n\n"
                                              "HIGHER: things stop further from it.  LOWER: closer contact.\n\nEXAMPLE: 0.3 is a good start.");
                        if (!it->perVertex) {
                            Label("Sink-in allowed", 8.0f);
                            SliderFloat("##xpen", &it->penetration, 0.0f, 5.0f, "%.2f units", ImGuiSliderFlags_AlwaysClamp);
                            if (IsItemDeactivatedAfterEdit()) {
                                g_changed = true;
                            }
                            HelpMarker("Sink-in allowed", "WHAT IT IS\nHow deep things may go into it before they're pushed out, in game units.\n\n"
                                                          "LOWER: stricter, may shake.  HIGHER: smoother, more sinking in.\n\nEXAMPLE: 1.0 to start; raise it if it shakes.");
                        }
                        if (SmallButton("Remove this mesh")) {
                            const auto name = it->mesh;
                            g_working.extraShapes.erase(it);
                            g_working.shapes.erase(name);
                            g_changed = true;
                            PopID();
                            break;
                        }
                    }
                } else if (!extra && CollapsingHeader(header.c_str(), 0)) {
                    Label("Ignore weak skin", 8.0f);
                    SliderFloat("##skinThreshold", &tune.skinThreshold, 0.0f, 0.9f, tune.skinThreshold > 0.0f ? "%.2f" : "off", ImGuiSliderFlags_AlwaysClamp);
                    if (IsItemDeactivatedAfterEdit()) {
                        g_changed = true;
                    }
                    HelpMarker("Ignore weak skin",
                        "WHAT IT IS\nOnly skin that a moving bone controls by MORE than this share takes part in collision (FSMP's weight-threshold).\n\n"
                        "WHY: where a breast joins the chest, the skin is only partly breast. That area touches your torso proxy all the "
                        "time and causes shaking. Ignoring weak skin leaves only the real breast surface colliding.\n\n"
                        "HIGHER: only the strongly moving middle of each part collides (smoother, less contact).\n"
                        "LOWER / off: all of it collides.\n\nEXAMPLE: 0.3-0.5 for the body shape when it collides with a torso proxy.");

                    std::string marginFmt = std::format("x%.2f (file {:.3g})", shape.margin);
                    Label("Padding", 8.0f);
                    SliderFloat("##margin", &tune.margin, 0.1f, 50.0f, marginFmt.c_str(), kLog);
                    if (IsItemDeactivatedAfterEdit()) {
                        g_changed = true;
                    }
                    HelpMarker("Padding", "WHAT IT IS\nAn invisible cushion around this collision shape.\n\n"
                                          "HIGHER: hands, hair and other parts stop further away from it, so less sinking in.\n"
                                          "LOWER: things come closer and can sink in.\n\n"
                                          "EXAMPLE: hair sinks into the shoulders -> raise Padding on the body shape. Too high looks like hovering.");

                    std::string penFmt = std::format("x%.2f (file {:.3g})", shape.penetration);
                    Label("Sink-in allowed", 8.0f);
                    SliderFloat("##pen", &tune.penetration, 0.05f, 20.0f, penFmt.c_str(), kLog);
                    if (IsItemDeactivatedAfterEdit()) {
                        g_changed = true;
                    }
                    HelpMarker("Sink-in allowed", "WHAT IT IS\nHow deep something may go into this shape before it's pushed back out.\n\n"
                                                  "LOWER: stricter, almost no sinking in, but can shake/jitter.\n"
                                                  "HIGHER: softer contact, smoother, more sinking in.\n\n"
                                                  "EXAMPLE: parts shake when touching -> raise this a little.");

                    // tags of OTHER items (not shapes in this file) - grouped and explained
                    std::vector<std::string> otherTags;
                    for (const auto& tag : shape.noCollideTags) {
                        const bool inFile = std::ranges::any_of(shapes, [&](const auto& s2) { return HasTag(s2.tags, tag); });
                        if (!inFile) {
                            otherTags.push_back(tag);
                        }
                    }
                    if (!otherTags.empty()) {
                        std::string node = std::format("Tags of other items this shape ignores ({})", otherTags.size());
                        if (TreeNode(node.c_str())) {
                            TextWrapped("%s", "These are NOT parts of your body. They are names used by hair, clothing and accessory mods "
                                              "(and their invisible 'virtual' helper meshes). Ticked = passes through that item. "
                                              "They only matter while you wear such an item. Hover a tag to see what it usually is.");
                            Flow flow;
                            for (const auto& tag : otherTags) {
                                flow.Next(tag.c_str());
                                bool ignored = !HasTag(tune.allowTags, tag);
                                if (Checkbox(tag.c_str(), &ignored)) {
                                    if (ignored) {
                                        std::erase_if(tune.allowTags, [&](const std::string& x) { return SameTag(x, tag); });
                                    } else {
                                        tune.allowTags.push_back(tag);
                                    }
                                    g_changed = true;
                                }
                                SetItemTooltip("%s", TagInfo(tag).c_str());
                            }
                            TreePop();
                        }
                    } else {
                        TextDisabled("%s", "No other items' tags on this shape.");
                    }
                }
                StoreTune(shape.name, tune);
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
                        const std::string key = (param.allZero ? "cbpc.set." : "cbpc.") + param.name;
                        if (param.allZero) {
                            std::string fmt = "set to %.3f (file 0)";
                            const auto [lo, hi] = GetRange(key, -20.0f, 20.0f);
                            SliderFloat("##v", &tune.add, lo, hi, fmt.c_str(), ImGuiSliderFlags_AlwaysClamp);
                        } else {
                            std::string fmt = std::format("x%.2f (file {:.3g})", param.sample);
                            const auto [lo, hi] = GetRange(key, 0.05f, 10.0f);
                            SliderFloat("##v", &tune.mul, lo, hi, fmt.c_str(), kLog);
                        }
                        if (IsItemDeactivatedAfterEdit()) {
                            g_cbpcChanged = true;
                        }
                        if (param.allZero) {
                            RangeMenu(key, param.name.c_str(), -20.0f, 20.0f, ImGuiSliderFlags_AlwaysClamp);
                        } else {
                            RangeMenu(key, param.name.c_str(), 0.05f, 10.0f, kLog);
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

        // ---------------- real size tab ----------------
        void SizeTab(const Tuner::Snapshot& a_snap)
        {
            TextWrapped("%s", "Bigger body parts get heavier, smaller ones lighter, measured from the real body in game.");
            Spacing();

            if (Checkbox("Scale weight with real size", &g_working.size.enabled)) {
                g_changed = true;
            }
            HelpMarker(kSizeHelp.label, kSizeHelp.text);

            BeginDisabled(!g_working.size.enabled);
            Label(kEffectHelp.label, 8.0f);
            SliderFloat("##sizeEffect", &g_working.size.effect, 0.0f, 2.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(kEffectHelp.label, kEffectHelp.text);
            EndDisabled();

            Spacing();
            if (!a_snap.hasMeasured) {
                TextWrapped("%s", "Not measured yet. It's measured every time the tuning is put on your character, or press Measure now.");
            } else if (BeginTable("##sizes", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                TableSetupColumn("Part");
                TableSetupColumn("Size vs normal");
                TableSetupColumn("Weight");
                TableSetupColumn("Room");
                TableHeadersRow();
                for (int i = 0; i < kPartCount; ++i) {
                    if (a_snap.measured[i] <= 0.0) {
                        continue;
                    }
                    TableNextRow();
                    TableNextColumn();
                    Text("%s", PartName(static_cast<Part>(i)));
                    TableNextColumn();
                    Text("x%.2f", a_snap.scale.ratio[i]);
                    TableNextColumn();
                    Text("x%.2f", a_snap.scale.mass[i]);
                    TableNextColumn();
                    Text("x%.2f", a_snap.scale.room[i]);
                }
                EndTable();
                TextDisabled("%s", "Weight and room are added on top of your sliders.");
            }

            Spacing();
            if (Button("Use my current shape as normal")) {
                Tuner::UseCurrentSizeAsNormal();
            }
            HelpMarker(kNormalHelp.label, kNormalHelp.text);
            SameLine();
            if (Button("Measure now")) {
                Tuner::MeasureAgain();
            }
            SetItemTooltip("%s", "Measure the body again, for example after a weight-gain mod or RaceMenu changed it. (Closing RaceMenu measures by itself.)");
        }

        // ---------------- NPC tab ----------------
        void NpcTab()
        {
            auto& settings = Settings::Get();
            const auto snap = Npcs::GetSnapshot();

            TextWrapped("%s",
                "Puts your saved tuning on NPCs near you too. With Real size on, every NPC is measured, so bigger NPCs get heavier physics than smaller ones.");
            TextDisabled("%s", "NPCs get your SAVED values. Change sliders, press Save, and tuned NPCs update.");
            Spacing();

            bool on = settings.npcsOn;
            if (Checkbox("Use my tuning on NPCs", &on)) {
                settings.npcsOn = on;
                if (on) {
                    settings.saved = g_working;  // they get what you see
                    Tuner::SetSaved(settings.saved);
                    Npcs::TurnOn(settings.saved, settings.npcMax);
                } else {
                    Npcs::TurnOff();
                }
                settings.Save();
            }
            HelpMarker("Use my tuning on NPCs",
                "WHAT IT DOES\n"
                "On: your current values are saved and put on the nearest NPCs right away (one after another, about 4 per second), "
                "and on NPCs who show up later, up to the limit below.\n"
                "Off: every tuned NPC gets their original physics back.\n\n"
                "It only changes NPCs whose body has SMP physics turned on. Each NPC gets their own temporary copy of the file; "
                "nothing is stored in your save. After loading it's put on again by itself if this is on.\n\n"
                "COST: every tuned NPC is a physics file reload (a tiny hitch). Keep the limit low in big cities.");

            Label("Max NPCs", 8.0f);
            SliderInt("##npcMax", &settings.npcMax, 1, 40, "%d", ImGuiSliderFlags_AlwaysClamp);
            if (IsItemDeactivatedAfterEdit()) {
                settings.Save();
                Npcs::Update(settings.saved, settings.npcMax);
            }
            HelpMarker("Max NPCs",
                "WHAT IT IS\nHow many NPCs can have your tuning at the same time. The nearest ones come first.\n\n"
                "HIGHER: more NPCs tuned, more work when entering busy places.\n"
                "LOWER: lighter on performance.\n\n"
                "EXAMPLE: 10-15 is plenty; FSMP usually only simulates NPCs close to you anyway.");

            BeginDisabled(!settings.npcsOn);
            if (Button("Apply to NPCs near me again")) {
                Npcs::Update(settings.saved, settings.npcMax);
            }
            EndDisabled();
            SetItemTooltip("%s", "Re-applies your saved values and fills up to the limit with the nearest NPCs.");

            Spacing();
            Text("%d NPCs tuned", snap.tuned);
            if (snap.waiting > 0) {
                SameLine();
                TextColored(kYellow, "(%d waiting)", snap.waiting);
            }
            if (!snap.rows.empty() && BeginTable("##npcs", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                TableSetupColumn("NPC");
                TableSetupColumn("Status");
                TableSetupColumn("Biggest part");
                TableHeadersRow();
                for (const auto& row : snap.rows) {
                    TableNextRow();
                    TableNextColumn();
                    Text("%s", row.name.c_str());
                    TableNextColumn();
                    Text("%s", row.status.c_str());
                    TableNextColumn();
                    if (row.sizeRatio > 0.0f) {
                        Text("x%.2f", row.sizeRatio);
                    } else {
                        TextDisabled("-");
                    }
                }
                EndTable();
            }
        }

        // ---------------- drawing on your real character ----------------
        void DrawOverlay()
        {
            const auto& settings = Settings::Get();
            if (!settings.showOnBody || !g_overlayFile || g_overlayPart < 0) {
                Overlay::Want(nullptr, -1, false);
                return;
            }
            Overlay::Want(g_overlayFile, g_overlayPart, g_overlayAxes);
            auto* io = GetIO();
            auto* list = GetForegroundDrawList();
            if (!io || !list) {
                return;
            }
            const float W = io->DisplaySize.x;
            const float H = io->DisplaySize.y;
            const ImU32 axisColor[3] = { IM_COL32(255, 80, 80, 255), IM_COL32(90, 230, 90, 255), IM_COL32(110, 160, 255, 255) };
            const char* axisName[3] = { "X", "Y", "Z" };
            // the part's real skin: small dots, brighter where it belongs to the part more
            for (const auto& point : Overlay::Cloud()) {
                const int alpha = static_cast<int>(60 + 150 * point.weight);
                Draw::AddCircleFilled(list, ImVec2{ point.x * W, point.y * H }, 1.8f, IM_COL32(255, 165, 60, alpha), 6);
            }
            for (const auto& m : Overlay::Markers()) {
                const ImVec2 p{ m.x * W, m.y * H };
                if (m.hasAxes) {
                    for (int i = 0; i < 3; ++i) {
                        if (!m.axisVisible[i]) {
                            continue;
                        }
                        const ImVec2 e{ m.axis[i][0] * W, m.axis[i][1] * H };
                        Draw::AddLine(list, p, e, axisColor[i], 2.5f);
                        Draw::AddText(list, ImVec2{ e.x + 3, e.y - 7 }, axisColor[i], axisName[i], nullptr);
                    }
                }
                Draw::AddCircleFilled(list, p, 6.0f, kHighlight, 16);
                Draw::AddCircle(list, p, 9.0f, IM_COL32(0, 0, 0, 200), 16, 2.0f);
                if (!m.hasAxes) {
                    Draw::AddText(list, ImVec2{ p.x + 11, p.y - 7 }, kLabel, m.name.c_str(), nullptr);
                }
            }
        }

        // ---------------- presets ----------------
        void LoadPresetNow(const std::string& a_name, const Tuner::Snapshot& a_snap, std::string& a_message)
        {
            Settings loaded;
            if (!loaded.LoadFrom(Settings::PresetPath(a_name))) {
                a_message = "Couldn't read preset " + a_name;
                return;
            }
            auto&      settings = Settings::Get();
            const bool npcsWere = settings.npcsOn;
            settings = loaded;
            settings.Save();

            g_working = settings.saved;
            g_cbpc = settings.cbpc;
            g_comparing = false;
            Tuner::SetNormalSize(settings.sizeNormal);
            Tuner::SetSaved(settings.saved);
            Tuner::SetMode(settings.mode, settings.saved);

            // CBPC: write files that the preset changes, and put back files it doesn't
            for (const auto& file : a_snap.cbpcFiles) {
                const auto prefix = file->name + "|";
                const bool used = std::ranges::any_of(g_cbpc, [&](const auto& e) { return e.first.starts_with(prefix); });
                if (used || Cbpc::HasBackup(*file)) {
                    Tuner::ApplyCbpc(file, g_cbpc);
                }
            }

            if (settings.npcsOn) {
                Npcs::TurnOn(settings.saved, settings.npcMax);
            } else if (npcsWere) {
                Npcs::TurnOff();
            }
            a_message = "Loaded preset: " + a_name;
        }

        // ---------------- settings tab ----------------
        void SettingsTab(const Tuner::Snapshot& a_snap)
        {
            auto& settings = Settings::Get();

            static std::vector<std::string> presets;
            static bool                     presetsDirty = true;
            static char                     nameBuffer[64] = "";
            static std::string              message;
            static std::string              confirmDelete;

            SeparatorText("Presets");
            TextWrapped("%s", "A preset stores EVERYTHING: all sliders of every part, collision, real size, CBPC values, NPC settings, "
                              "these settings and your slider ranges. Load it in any save or new game.");
            TextDisabled("%s", "Your current values are also kept automatically between games (in BodyPhysicsTuner.ini).");

            if (presetsDirty) {
                presets = Settings::ListPresets();
                presetsDirty = false;
            }

            Label("New preset", 8.0f);
            SetNextItemWidth(GetFontSize() * 14.0f);
            InputText("##presetName", nameBuffer, sizeof(nameBuffer), 0, nullptr, nullptr);
            SameLine();
            const auto cleanName = Settings::CleanPresetName(nameBuffer);
            BeginDisabled(cleanName.empty());
            if (Button("Save preset")) {
                auto copy = settings;
                copy.saved = g_working;  // save what you see, saved or not
                copy.cbpc = g_cbpc;
                const bool exists = std::ranges::find(presets, cleanName) != presets.end();
                message = copy.SavePreset(cleanName) ? (exists ? "Updated preset: " : "Saved preset: ") + cleanName : "Couldn't save the preset. See the log.";
                presetsDirty = true;
            }
            EndDisabled();
            HelpMarker("Save preset", "Saves the values you see right now under this name, in Data\\SKSE\\Plugins\\BodyPhysicsTuner\\Presets. "
                                      "Same name = overwrite. Letters, numbers, spaces, - and _ only.");

            if (presets.empty()) {
                TextDisabled("%s", "No presets yet.");
            } else if (BeginTable("##presets", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                for (const auto& name : presets) {
                    PushID(name.c_str());
                    TableNextRow();
                    TableNextColumn();
                    AlignTextToFramePadding();
                    Text("%s", name.c_str());
                    TableNextColumn();
                    if (SmallButton("Load")) {
                        LoadPresetNow(name, a_snap, message);
                        std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", name.c_str());
                        confirmDelete.clear();
                    }
                    SetItemTooltip("%s", "Replaces all your current values with this preset and puts it on right away.");
                    SameLine();
                    if (confirmDelete == name) {
                        if (SmallButton("Really delete?")) {
                            Settings::DeletePreset(name);
                            message = "Deleted preset: " + name;
                            confirmDelete.clear();
                            presetsDirty = true;
                        }
                    } else if (SmallButton("Delete")) {
                        confirmDelete = name;
                    }
                    PopID();
                }
                EndTable();
            }
            if (!message.empty()) {
                TextColored(kGreen, "%s", message.c_str());
            }

            SeparatorText("While this menu is open");
            if (Checkbox("Keep the game running (see changes live)", &settings.keepGameRunning)) {
                settings.Save();
            }
            HelpMarker("Keep the game running",
                "WHAT IT IS\nSKSE Menu Framework freezes game time while its menu is open. Frozen time = frozen physics, so you "
                "can't see your changes until you close the menu.\n\n"
                "ON: time keeps running while this page is open, so you see every change move right away.\n"
                "OFF: frozen like other menus; close the menu to see the result.\n\n"
                "NOTE: the world really keeps going - don't tune in the middle of a fight.");
            if (Checkbox("Show on my body", &settings.showOnBody)) {
                settings.Save();
            }
            HelpMarker("Show on my body",
                "WHAT IT IS\nMarks the physics bones of the part you're editing right on your real character (orange dots). "
                "With Advanced open it also draws the X (red), Y (green) and Z (blue) arrows the numbers use.\n\n"
                "Use third person and move the menu window aside to see your character. Turn it off if it's in the way.");

            SeparatorText("RaceMenu");
            int raceMode = settings.raceMenuKeep ? 1 : 0;
            bool raceChanged = RadioButton("Pause my tuning in RaceMenu (safest)", &raceMode, 0);
            raceChanged |= RadioButton("Keep my tuning on in RaceMenu", &raceMode, 1);
            if (raceChanged) {
                settings.raceMenuKeep = raceMode == 1;
                settings.Save();
            }
            BeginDisabled(!settings.raceMenuKeep);
            Indent(GetFontSize() * 1.5f);
            if (Checkbox("Run physics in RaceMenu (experimental)", &settings.raceMenuLive)) {
                settings.Save();
            }
            Unindent(GetFontSize() * 1.5f);
            EndDisabled();
            HelpMarker("Run physics in RaceMenu",
                "WHY NOTHING MOVES IN RACEMENU\nRaceMenu pauses the game, and FSMP (by design) stops ALL physics while the game is paused "
                "and while RaceMenu is open. So even with your tuning on, nothing can move there.\n\n"
                "THIS OPTION un-pauses RaceMenu (the same trick SkyrimSouls uses for other menus), so FSMP keeps simulating and you see the "
                "physics while you edit.\n\n"
                "DOWNSIDES: the world keeps running while you're in RaceMenu (time passes, NPCs act). It is experimental: if RaceMenu "
                "misbehaves or crashes, turn it off.");
            if (a_snap.raceMenuOpen) {
                TextColored(a_snap.raceMenuLive ? kGreen : kYellow, "%s", a_snap.raceMenuLive ? "RaceMenu is running live right now." : "RaceMenu is paused right now.");
            }
            HelpMarker("RaceMenu",
                "WHAT IT IS\nRaceMenu rebuilds your character every time you move a slider there, and that puts back the original physics file.\n\n"
                "PAUSE: the tuner stays out of RaceMenu and puts your tuning back after you close it (after the delay below).\n"
                "KEEP ON: the tuner checks every second while RaceMenu is open; when RaceMenu has reset the physics, it waits the "
                "delay below (so RaceMenu and other mods can finish) and then puts your tuning back.\n\n"
                "If RaceMenu ever crashes with KEEP ON, switch back to PAUSE or raise the delay.");
            Label("Delay", 8.0f);
            if (SliderFloat("##raceDelay", &settings.raceMenuDelay, 0.5f, 10.0f, "%.1f seconds", ImGuiSliderFlags_AlwaysClamp)) {
            }
            if (IsItemDeactivatedAfterEdit()) {
                settings.Save();
            }
            HelpMarker("Delay",
                "WHAT IT IS\nHow long the tuner waits after RaceMenu opens, closes or rebuilds your character before it puts your tuning "
                "back on.\n\nLONGER: safer with many mods (more time for them to finish).\nSHORTER: your tuning comes back sooner.\n\n"
                "EXAMPLE: 2 s is fine for most setups; try 4-5 s with a big load order.");

            SeparatorText("Slider ranges");
            TextWrapped("%s", "Right-click any slider to set your own Min and Max (for offsets you can make it the same both ways). "
                              "Ctrl+click a slider to type an exact number.");
            if (settings.ranges.empty()) {
                TextDisabled("%s", "No custom ranges.");
            } else {
                std::string removeKey;
                for (const auto& [key, range] : settings.ranges) {
                    PushID(key.c_str());
                    Text("%s: %.3g to %.3g", key.c_str(), range.first, range.second);
                    SameLine();
                    if (SmallButton("Default")) {
                        removeKey = key;
                    }
                    PopID();
                }
                if (!removeKey.empty()) {
                    settings.ranges.erase(removeKey);
                    settings.Save();
                }
                if (SmallButton("Reset all ranges")) {
                    settings.ranges.clear();
                    settings.Save();
                }
            }
        }

        double SecondsNow()
        {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        // ---------------- the page ----------------
        void __stdcall Render()
        {
            auto& settings = Settings::Get();
            const auto snap = Tuner::GetSnapshot();
            g_changed = false;
            g_overlayFile = snap.file;
            g_overlayPart = -1;
            g_overlayAxes = false;
            struct DrawAtEnd
            {
                ~DrawAtEnd() { DrawOverlay(); }
            } drawAtEnd;

            // the menu framework freezes time while it's open; frozen time = frozen physics
            if (settings.keepGameRunning) {
                if (auto* main = RE::Main::GetSingleton()) {
                    main->GetRuntimeData().freezeTime = false;
                }
            }

            // the core may set "normal size" (first measurement / button): keep it in the INI
            if (snap.normal != settings.sizeNormal && std::ranges::any_of(snap.normal, [](double v) { return v > 0.0; })) {
                settings.sizeNormal = snap.normal;
                settings.Save();
            }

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
            if (snap.tuningActive && snap.lastApplySeconds > 0.0) {
                const int ago = static_cast<int>(SecondsNow() - snap.lastApplySeconds);
                const auto when = ago < 2 ? std::string("just now") : (ago < 120 ? std::format("{} s ago", ago) : std::format("{} min ago", ago / 60));
                TextColored(ago < 3 ? kGreen : kGrey, "Applied %s: %d values differ from the original file", when.c_str(), snap.lastChangedValues);
                SetItemTooltip("Your character now uses: %s", snap.activeFile.c_str());
                if (!snap.lastChanges.empty() && TreeNode("What changed")) {
                    BeginChild("##changes", ImVec2{ 0, GetFontSize() * 9.0f }, ImGuiChildFlags_Border, 0);
                    for (const auto& line : snap.lastChanges) {
                        TextUnformatted(line.c_str());
                    }
                    if (static_cast<int>(snap.lastChanges.size()) < snap.lastChangedValues) {
                        TextDisabled("...and %d more", snap.lastChangedValues - static_cast<int>(snap.lastChanges.size()));
                    }
                    EndChild();
                    TreePop();
                }
            }
            if (!settings.keepGameRunning) {
                TextColored(kYellow, "%s", "Game time is frozen while this menu is open, so physics won't move until you close it. (Settings tab)");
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
                TextColored(kYellow, "%s", "Paused while RaceMenu is open. Your tuning comes back after you close it. (Settings tab: you can keep it on in RaceMenu.)");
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
                            PartTab(static_cast<Part>(i), info, snap);
                            PopID();
                            EndTabItem();
                        }
                    }
                    if (!snap.file->shapes.empty() && BeginTabItem("Collision", nullptr, 0)) {
                        CollisionTab(*snap.file, snap);
                        EndTabItem();
                    }
                    if (BeginTabItem("Size", nullptr, 0)) {
                        SizeTab(snap);
                        EndTabItem();
                    }
                    if (BeginTabItem("NPCs", nullptr, 0)) {
                        NpcTab();
                        EndTabItem();
                    }
                }
                if (!snap.cbpcFiles.empty() && BeginTabItem("CBPC", nullptr, 0)) {
                    CbpcTab(snap);
                    EndTabItem();
                }
                if (BeginTabItem("Settings", nullptr, 0)) {
                    SettingsTab(snap);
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
                "WHEN DOES IT UPDATE?\n"
                "On: the moment you LET GO of a slider (or finish typing a number), the tuner writes a new physics file and FSMP "
                "reloads it - about half a second to a second. Dragging alone doesn't apply anything yet.\n"
                "Off: nothing changes until you press Apply.\n\n"
                "The line at the top ('Applied just now...') turns green each time it really happened. Open 'What changed' to see every value.");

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
                Npcs::Update(settings.saved, settings.npcMax);
            }
            SetItemTooltip("%s", "Keep these values. With \"On my character\" they are put on automatically from now on. Tuned NPCs update too.");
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
            TextDisabled("%s", "Only your character is changed (and NPCs, if you turn that on). Right-click a slider for your own range.");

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
