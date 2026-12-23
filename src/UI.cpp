#include "UI.h"

#include "Forces.h"
#include "Frame.h"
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
        Tuning    g_soft{};              // the same for SOFTBODY's own physics file
        Tuner::Channel g_channel = Tuner::kBody;  // which of the two the open tab edits
        bool      g_softChanged = false;
        bool      g_changed = false;     // an SMP value changed this frame -> apply
        bool      g_comparing = false;
        CbpcTunes g_cbpc{};              // what the CBPC sliders show
        bool      g_cbpcChanged = false;
        int       g_cbpcFile = 0;

        // "show on my body": which part the open tab edits this frame
        std::shared_ptr<const PhysicsXml::File> g_overlayFile;
        RE::FormID                              g_overlayAddon = 0;
        int                                     g_overlayPart = -1;
        bool                                    g_overlayAxes = false;

        Tuning& Edit() { return g_channel == Tuner::kSoftbody ? g_soft : g_working; }

        constexpr const char* kVersion = "2.13.0";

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
            "The pull toward the floor. It follows the world, not the body: standing, the part hangs toward your feet; lying on your back, it falls toward the floor.\n"
            "\n"
            "Tick the box to use your own value. Unticked, the file's own value is used (shown greyed out). Body files usually use only 0.05-0.15 of real gravity, which is why parts seem to float.\n"
            "\n"
            "HIGHER: pulled down harder.  LOWER: floats more. 0 = no gravity.\n"
            "\n"
            "EXAMPLE: 1.0 = normal Earth gravity.\n"
            "\n"
            "ABOVE 1: FSMP itself never goes above 1.0, so the tuner adds weight instead - the same extra drop, with a slower swing.\n"
            "\n"
            "If it stops partway, the part reached its movement limit: raise Range, or use Let it hang, which makes the room by itself." };
        constexpr Help kHangHelp{ "Let it hang",
            "WHAT IT IS\n"
            "Pick how far the part hangs down, and the tuner works out the spring strength, gravity and room for it. It finds the real direction of the floor on your body by itself.\n"
            "\n"
            "HIGHER: hangs lower and swings slower, in every pose.\n"
            "LOWER: back to how the file holds it up. 0 = off.\n"
            "\n"
            "EXAMPLE: breasts at 0.3 hang about 3 cm lower, at 0.6 about 7 cm, at 1.0 about 11 cm (the tip a bit more). The line under the sliders shows the drop for your body.\n"
            "\n"
            "Side-to-side and forward/back firmness stay as they were. Very high values can stretch the skin." };
        constexpr Help kWeightHelp{ "Weight",
            "WHAT IT IS\n"
            "How heavy the part is (its mass). On the same springs, twice the weight hangs twice as far down and swings slower.\n"
            "\n"
            "HIGHER: sits lower, swings slower and longer, takes more to get it moving.\n"
            "LOWER: light and quick, sits higher.\n"
            "\n"
            "EXAMPLE: x2 = clearly heavier. x0.6 = light and perky.\n"
            "\n"
            "GOOD TO KNOW: with the file's low gravity you mostly feel weight in movement. To also see it standing still, tick Real gravity or raise Let it hang.\n"
            "'Real size' (Size tab) can set the weight for you from how big the part really is." };
        constexpr Help kSagHelp{ "Sag",
            "WHAT IT IS\n"
            "A fixed droop: the part's resting point is moved down. It's tied to the body, so it points toward the feet even when you lie down.\n"
            "\n"
            "HIGHER: rests lower all the time.  LOWER: x0 = the file's built-in droop is gone.\n"
            "\n"
            "If your file has no built-in droop for this part, above x1 adds one: x2 = about 1.4 cm lower, x3 = about 2.8 cm. Below x1 does nothing then.\n"
            "\n"
            "For a droop that follows real gravity, use Let it hang instead." };
        constexpr Help kCalmHelp{ "Calm",
            "WHAT IT IS\n"
            "How quickly movement dies down after something moves the part (a step, a jump, a hit). "
            "Think of it as how thick the 'air' around the part is.\n\n"
            "HIGHER: one or two swings and it's still. Heavy, calm look.\n"
            "LOWER: keeps wobbling and jiggling for longer after each movement.\n\n"
            "EXAMPLE: x2 = settles almost at once after you stop running. x0.5 = keeps bouncing for a while." };
        constexpr Help kFirmHelp{ "Firmness",
            "WHAT IT IS\n"
            "How strongly the part springs back to its place. This is what holds it up against gravity.\n"
            "\n"
            "HIGHER: firm, moves little, snaps back fast.\n"
            "LOWER: soft, moves a lot, gravity pulls it down further.\n"
            "\n"
            "EXAMPLE: x0.3 = soft. x2 = tight.\n"
            "\n"
            "THE LIMIT: the physics engine never uses more spring strength than fits the part's weight. Many files are already at that limit. Then going above x1 can't make it firmer (you'll see a note below the sliders). Going below x1 always works." };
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
            "How much the part rebounds when it hits its movement limit or touches something.\n"
            "\n"
            "HIGHER: springy rebound.  LOWER: soft, dead stop.\n"
            "\n"
            "EXAMPLE: x0.5 = soft and natural. x3 = bouncy.\n"
            "Where your file has 0, going above x1 adds bounce from there." };

        // advanced rows: each one says what X, Y and Z do.
        // "Show on my body" draws the real directions on your character: X = red, Y = green, Z = blue.
        // The arrows show where the part goes when a number gets bigger, so the texts can simply talk about arrows.
#define BPT_AXES "\n\nTHE THREE NUMBERS: X = red arrow, Y = green arrow, Z = blue arrow on your body.\n"
        constexpr const char* kRoomMinusHelp =
            "WHAT IT IS\nHow far the part may move AGAINST each arrow (away from where it points) before it stops."
            BPT_AXES
            "HIGHER: more room that way.  LOWER: stops sooner.\n\n"
            "EXAMPLE: if the blue arrow points UP, a higher Z here lets the part drop further.\n"
            "Where the file has 0 (locked), going above x1 opens that direction.";
        constexpr const char* kRoomPlusHelp =
            "WHAT IT IS\nHow far the part may move ALONG each arrow before it stops."
            BPT_AXES
            "HIGHER: more room that way.  LOWER: stops sooner.\n\n"
            "EXAMPLE: if the blue arrow points at the floor, a higher Z here lets the part drop further.\n"
            "Where the file has 0 (locked), going above x1 opens that direction.";
        constexpr const char* kTiltMinusHelp =
            "WHAT IT IS\nHow far the part may TURN around each arrow, one way. Think of the arrow as the axle of a wheel."
            BPT_AXES
            "HIGHER: tips further that way.  LOWER: stays more upright.\n\n"
            "EXAMPLE: the axle that points sideways makes it nod up and down.";
        constexpr const char* kTiltPlusHelp =
            "WHAT IT IS\nHow far the part may TURN around each arrow, the other way."
            BPT_AXES
            "HIGHER: tips further.  LOWER: stays more upright.";
        constexpr const char* kStiffHelp =
            "WHAT IT IS\nSpring strength along each arrow (Firmness, one direction at a time)."
            BPT_AXES
            "HIGHER: holds its place that way.  LOWER: gives way that way.\n\n"
            "EXAMPLE: lower only the arrow that points up or down: it drops more under gravity but sways sideways the same.";
        constexpr const char* kTiltStiffHelp =
            "WHAT IT IS\nHow strongly it is turned back to its original angle, around each arrow."
            BPT_AXES
            "HIGHER: keeps pointing the way it was modeled.  LOWER: tips and droops more easily.";
        constexpr const char* kSpringDampHelp =
            "WHAT IT IS\nHow quickly movement along each arrow settles (Calm, one direction at a time)."
            BPT_AXES
            "HIGHER: that movement stops sooner.  LOWER: keeps going longer.\n\n"
            "EXAMPLE: raise only the up/down arrow: the bounce dies quickly, side sway stays lively.";
        constexpr const char* kTiltDampHelp =
            "WHAT IT IS\nHow quickly rocking around each arrow settles."
            BPT_AXES
            "HIGHER: stops rocking sooner.  LOWER: rocks longer.";
        constexpr const char* kRestOffsetHelp =
            "WHAT IT IS\nMoves where the part rests, in game units (1 unit = about 1.4 cm). It's fixed to the body, so it doesn't care how you are lying."
            BPT_AXES
            "PLUS: rests further ALONG that arrow.  MINUS: the other way.\n\n"
            "EXAMPLE: blue arrow points at the floor and Z is +1.5 = rests about 2 cm lower.";
        constexpr const char* kRestAngleHelp =
            "WHAT IT IS\nTurns the resting position around each arrow, in radians (0.1 = about 6 degrees)."
            BPT_AXES
            "If it turns the wrong way, use the opposite sign.\n\nEXAMPLE: 0.15 on the sideways axle = points a little more up or down.\n"
            "It only shows if there is Tilt room for it.";
        constexpr const char* kLinBounceHelp =
            "WHAT IT IS\nHow much it rebounds when it hits its movement limit, per arrow."
            BPT_AXES
            "HIGHER: springs back off the limit.  LOWER: soft stop.";
        constexpr const char* kAngBounceHelp =
            "WHAT IT IS\nHow much it rebounds when it reaches its tilt limit, around each arrow."
            BPT_AXES
            "HIGHER: springs back.  LOWER: soft stop.";
        constexpr const char* kInertiaHelp =
            "WHAT IT IS\nHow hard it is to start or stop the part turning (resistance to rotation)."
            BPT_AXES
            "Here the arrows are the bone's own directions.\n"
            "HIGHER: turns slowly and steadily, like something heavy.  LOWER: twists and flicks quickly.";
        constexpr const char* kComHelp =
            "WHAT IT IS\nMoves the bone's balance point, in game units. Like moving the weight on a pendulum: the further away, the more it swings and tips."
            BPT_AXES
            "Here the numbers use the bone's own directions, which can differ from the arrows. Try small steps like 0.5.";
        constexpr const char* kFrictionHelp =
            "WHAT IT IS\nHow much it grips instead of sliding when it touches something. One number, no direction.\n\n"
            "HIGHER: sticks and drags along.  LOWER: slides off easily.\nWhere your file has 0, going above x1 adds friction.";
        constexpr const char* kRollingHelp =
            "WHAT IT IS\nResistance to rolling along a surface it touches. One number.\n\n"
            "HIGHER: doesn't roll, stays put.  LOWER: rolls more easily.\nWhere your file has 0, going above x1 adds it.";
        constexpr const char* kMarginHelp =
            "WHAT IT IS\nMultiplies the invisible collision cushion for the skin of these bones. One number.\n\n"
            "HIGHER: touches things sooner, sinks in less.  LOWER: closer contact.\n\n"
            "EXAMPLE: 3 = hands rest on the surface instead of sinking in.";
#undef BPT_AXES

        // size
        constexpr Help kSizeHelp{ "Real size",
            "WHAT IT IS\n"
            "Measures how big each part really is on your character (BodySlide, RaceMenu and weight together) and gives it the "
            "physics of that size: twice the volume = twice the weight.\n\n"
            "The springs grow with it too, like real tissue does, but less than the weight. So big parts swing slower and further, small ones "
            "quicker and less.\n\n"
            "Breasts and butt also get full real gravity: they hang lower the bigger they are and lean with you when you bend over or lie down.\n\n"
            "Breasts copy measurements of a real one: soft while it rises, caught firmly when it drops. (Bodies built like 3BA. Others use one "
            "spring that is equal both ways.)\n\n"
            "Too much or too little? Use Heaviness below.\n\n"
            "Real gravity or Let it hang on a part's own tab take over for that part.\n\n"
            "Parts that measure less than 50 ml are left alone." };
        constexpr Help kEffectHelp{ "Size effect",
            "WHAT IT IS\n"
            "How strongly size changes the weight.\n\n"
            "1.0 = physically real: twice the volume = twice the weight.\n"
            "HIGHER: size matters even more (exaggerated).\n"
            "LOWER: size matters less. 0 = size has no effect.\n\n"
            "EXAMPLE: 0.5 = twice the volume gives about 1.4x the weight." };
        constexpr Help kHeavyHelp{ "Heaviness",
            "WHAT IT IS\n"
            "How low the breasts and butt hang, and a little how slowly they react. How much they move is the Swing slider.\n"
            "Breasts get down mostly by tilting: the front points lower and the base stays closer to the chest, like on a real body.\n\n"
            "HIGHER: hangs lower and tilts more.\n"
            "LOWER: stays closer to the shape you made in BodySlide.\n\n"
            "The bigger the part, the more this does. It does nothing on a part that uses Real gravity or Let it hang." };
        constexpr Help kSwingHelp{ "Swing",
            "WHAT IT IS\n"
            "How FAR breasts and butt move when you walk, run, turn and land. How long they keep moving is After-swing.\n\n"
            "0 = held firmly, like in a good bra: follows the body, no extra swinging.\n"
            "1 = a bare breast without any support, as measured. In Skyrim that looks wild on big ones, because the character bobs, starts and "
            "stops much harder than a real person.\n\n"
            "EXAMPLE: flies all over the place? Lower it. Looks stiff? Raise it a little." };
        constexpr Help kAfterHelp{ "After-swing",
            "WHAT IT IS\n"
            "How LONG breasts and butt keep moving after you stop, turn or land.\n\n"
            "0 = still almost at once.\n"
            "1 = keeps wobbling for several seconds.\n\n"
            "Big ones keep moving longer than small ones by themselves." };
        constexpr Help kTiltHelp{ "Tilt",
            "WHAT IT IS\n"
            "How far the breasts turn down under their weight. They turn as a whole, so they keep their shape.\n\n"
            "0 = keep the angle from BodySlide.\n"
            "HIGHER: the front points lower.\n\n"
            "The bigger the breasts, the more this does." };
        constexpr Help kSinkHelp{ "Sink",
            "WHAT IT IS\n"
            "How far the breasts slide down without turning.\n\n"
            "0 = the upper edge stays where it is.\n"
            "HIGHER: sits lower on the chest, but stretches the skin above and looks flatter." };
        constexpr Help kSideHelp{ "Sideways",
            "WHAT IT IS\n"
            "How much the breasts move left and right when you turn, lean or walk.\n\n"
            "HIGHER: sway further to the sides.\n"
            "LOWER: stay in the middle. Lower it if they go through your arms or each other." };
        constexpr Help kFrontHelp{ "Front jiggle",
            "WHAT IT IS\n"
            "Extra movement of the front half and the nipple, on top of the whole breast moving.\n\n"
            "0 = the breast moves as one piece and keeps its shape best.\n"
            "HIGHER: softer front. High values bend the shape." };
        constexpr Help kPressHelp{ "Press into chest",
            "WHAT IT IS\n"
            "How far the breasts can be pushed back into the chest, for example when you start to run.\n\n"
            "0 = the chest is a wall.\n"
            "HIGHER: more squash. High values can go through the body." };
        constexpr Help kClearHelp{ "Keep off body",
            "WHAT IT IS\n"
            "When a breast tilts, its underside turns toward the ribs. This moves the breast forward a little so it doesn't end up inside.\n\n"
            "HIGHER: raise it if the underside goes into the body.\n"
            "LOWER: closer to the chest. Lower it if you see a gap or stretched skin." };
        constexpr Help kStretchHelp{ "Squash and stretch",
            "WHAT IT IS\n"
            "Flesh keeps its volume. This draws a breast thinner while it's pulled long and rounder while it's pressed together.\n\n"
            "0 = off.\n"
            "1 = as much as real volume would need. It's subtle, a few percent.\n"
            "HIGHER: exaggerated, like in a cartoon.\n\n"
            "Only on your own character. It's experimental: turn it off if the skin or its light looks wrong." };
        constexpr Help kBrakeHelp{ "Speed brake",
            "WHAT IT IS\n"
            "Slows down fast movement only. Small, slow movement stays free.\n\n"
            "When your steps match the breast's own rhythm, every step adds a bit and it swings higher and higher. This stops that.\n\n"
            "HIGHER: calmer when you run and land.\n"
            "LOWER: wilder. 0 = off." };
        constexpr Help kRibsHelp{ "Rib contact",
            "WHAT IT IS\n"
            "A rounded, invisible ribcage behind the breasts. When a breast gets pushed down or back, its underside comes to rest on it.\n\n"
            "HIGHER: firmer ribs.\n"
            "LOWER: sinks in more. 0 = off." };
        constexpr Help kNormalHelp{ "Normal size",
            "WHAT IT IS\n"
            "The volume that counts as x1. Bigger than that gets heavier, smaller gets lighter. NPCs are compared to the same numbers.\n"
            "\n"
            "Breasts start at 1000 ml for both together: about the median of real women in medical 3D scans (515 ml each).\n"
            "For the other parts there is no good real-life number for exactly this patch of skin, so the first measurement of your own body is used.\n"
            "\n"
            "Change a number to whatever you call normal, or press the button to use your shape right now." };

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
            { "Natural gravity", "Hangs a little, like in real life. Looks right standing and lying down.",
                MakePreset(false, 0.5f, 1.0f, 1.0f, 1.2f, 1.0f, 1.0f, 1.0f, 0.3f) },
            { "Heavy & calm", "Heavier, hangs lower, settles quickly. Little jiggle.",
                MakePreset(false, 0.5f, 1.5f, 1.0f, 1.8f, 1.0f, 1.0f, 0.6f, 0.55f) },
            { "Hanging (hair-like)", "Drops as a whole and follows gravity in every pose.",
                MakePreset(false, 0.5f, 1.0f, 1.0f, 1.4f, 0.5f, 1.2f, 0.5f, 1.0f) },
            { "Firm", "Holds its shape, moves little.",
                MakePreset(false, 0.5f, 1.0f, 1.0f, 1.4f, 1.8f, 0.7f, 0.8f, 0.0f) },
            { "Soft & bouncy", "Light, soft and lively.",
                MakePreset(false, 0.5f, 0.9f, 1.0f, 0.6f, 0.4f, 1.4f, 1.5f, 0.1f) },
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
        void AdvancedSection(PartTune& t, const Axis3& a_down)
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
            // which number makes it hang lower, measured on this body
            {
                std::string text;
                const char* names[3] = { "X", "Y", "Z" };
                for (int i = 0; i < 3; ++i) {
                    if (std::abs(a_down[i]) > 0.5f) {
                        text += std::format("{}{} {}", text.empty() ? "" : ", ", names[i], a_down[i] > 0 ? "along the arrow" : "against the arrow");
                    }
                }
                if (!text.empty()) {
                    TextColored(kGreen, "Down to the floor, on your body: %s", text.c_str());
                }
            }
            HelpMarker("The arrows", "With 'Show on my body' on (Settings tab), each physics bone of this part gets a dot on your real "
                                     "character, and while Advanced is open, three arrows: red = X, green = Y, blue = Z. They show the "
                                     "exact directions these numbers use on YOUR body.\n\n"
                                     "An arrow shows where the part goes when that number gets bigger.\n\n"
                                     "Moving numbers (room, stiffness, offset...) work ALONG an arrow. Turning numbers (tilt...) work AROUND "
                                     "an arrow, like a wheel spinning on it as its axle.");

            SeparatorText("Movement room");
            AxisRow("##lower", "Room against the arrow", kRoomMinusHelp, a.lowerLimit, 0.05f, 6.0f, mulFmt, kLog);
            AxisRow("##upper", "Room along the arrow", kRoomPlusHelp, a.upperLimit, 0.05f, 6.0f, mulFmt, kLog);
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

            SeparatorText("Direction of Let it hang");
            Label("Direction", 12.0f);
            bool axisChanged = RadioButton("Automatic##hangA", &t.hangAxis, -1);
            SameLine();
            axisChanged |= RadioButton("X##hangX", &t.hangAxis, 0);
            SameLine();
            axisChanged |= RadioButton("Y##hangY", &t.hangAxis, 1);
            SameLine();
            axisChanged |= RadioButton("Z##hangZ", &t.hangAxis, 2);
            if (axisChanged) {
                g_changed = true;
            }
            HelpMarker("Direction of Let it hang", "WHAT IT IS\nAutomatic measures on your standing body which way the floor is. Leave it there.\n\n"
                                                   "Only if a part clearly hangs in the wrong direction, pick the arrow that points up or down.");

            Spacing();
            if (SmallButton("Reset advanced")) {
                a = Advanced{};
                t.hangAxis = -1;
                g_changed = true;
            }
        }

        // ---------------- one SMP body part tab ----------------
        void PartTab(Part a_part, const PhysicsXml::PartInfo& a_info, const Tuner::Snapshot& a_snap, const Tuner::View& a_view)
        {
            const int partIndex = static_cast<int>(a_part);
            auto&     t = Edit().parts[partIndex];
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
                SliderRow("##sag", kSagHelp, &t.sag, 0.0f, 5.0f, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderRow("##calm", kCalmHelp, &t.calm, 0.1f, 10.0f, "x%.2f", kLog);
                SliderRow("##firmness", kFirmHelp, &t.firmness, 0.01f, 10.0f, "x%.2f", kLog);
                SliderRow("##range", kRangeHelp, &t.range, 0.1f, 6.0f, "x%.2f", kLog);
                SliderRow("##bounce", kBounceHelp, &t.bounce, 0.0f, 4.0f, "x%.2f", ImGuiSliderFlags_AlwaysClamp);

                // ---- what it does on your body ----
                Spacing();
                const auto& before = a_view.dropFile[partIndex];
                const auto& after = a_view.dropNow[partIndex];
                if (after.known) {
                    const float cm = PhysicsXml::kCmPerUnit;
                    TextColored(kGreen, "Hangs about %.1f cm", after.units * cm);
                    SameLine();
                    TextDisabled("(original file: %.1f cm)", before.units * cm);
                    HelpMarker("Hangs about",
                        "WHAT IT IS\nHow far the lowest bone of this part rests below its modeled place, standing still. It's calculated from the "
                        "values on your character right now, the same way the physics engine balances gravity and springs. "
                        "Collisions with other shapes are not included.\n\n"
                        "It updates when a change has been applied.");
                    if (after.atLimit && t.hang <= 0.0f) {
                        TextColored(kYellow, "%s", "It rests on its movement limit: more gravity or weight can't pull it lower. Raise Range or Let it hang.");
                    }
                }
                if (a_view.capped[partIndex] > 0 && t.firmness >= 1.0f && t.hang <= 0.0f) {
                    TextDisabled("%d of %d springs already pull as hard as the engine allows: Firmness above x1 won't add much.",
                        a_view.capped[partIndex], a_info.genericSprings);
                }
                if (!a_info.hasSag && t.sag < 1.0f) {
                    TextDisabled("%s", "Sag below x1 does nothing here: your file has no built-in droop for this part.");
                }
                if (Edit().size.enabled && a_snap.measured[partIndex] > 0.0) {
                    TextDisabled("Real size: %.0f ml = x%.2f of normal -> weight x%.2f, room x%.2f (Size tab)",
                        a_snap.measured[partIndex], a_snap.scale.ratio[partIndex], a_snap.scale.mass[partIndex], a_snap.scale.room[partIndex]);
                }

                Spacing();
                if (SmallButton("Reset this part")) {
                    t = PartTune{};
                    g_changed = true;
                }

                Spacing();
                if (CollapsingHeader("Advanced - every SMP setting", 0)) {
                    g_overlayAxes = true;
                    AdvancedSection(t, a_view.downOf[partIndex]);
                }
            }
            EndChild();

            SameLine();
            BeginChild("##diagram", ImVec2{ diagramWidth - 8.0f, 0 }, 0, 0);
            DrawBody(a_part, a_info.bones, a_info.springs, a_info.boneNames);
            EndChild();
        }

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
            const auto it = Edit().shapes.find(a_name);
            return it != Edit().shapes.end() ? it->second : ShapeTune{};
        }

        void StoreTune(const std::string& a_name, const ShapeTune& a_tune)
        {
            if (a_tune == ShapeTune{}) {
                Edit().shapes.erase(a_name);
            } else {
                Edit().shapes[a_name] = a_tune;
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

        void CollisionTab(const PhysicsXml::File& a_file, const Tuner::View& a_snap)
        {
            // your file's shapes + the collision meshes you added yourself
            std::vector<PhysicsXml::ShapeInfo> shapes = a_file.shapes;
            std::vector<std::string>           extraNames;
            for (const auto& extra : Edit().extraShapes) {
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

            static const PhysicsXml::File* askedFor[Tuner::kChannels]{};
            if (askedFor[g_channel] != &a_file) {
                askedFor[g_channel] = &a_file;
                Tuner::InspectShapes(extraNames, g_channel);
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
                Tuner::InspectShapes(extraNames, g_channel);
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
                if (isExtra(r.name)) {
                    continue;  // your own meshes get their own, more exact check below
                }
                if (r.found && r.moves && r.vertices > 3000) {
                    TextColored(kYellow, "'%s' is a big mesh (%u points) that contains %s - most likely your whole body. "
                                         "Those parts can't collide with the rest of that same mesh.",
                        r.name.c_str(), r.vertices, PartsText(r).c_str());
                    HelpMarker("Why", "SMP collides one shape with ANOTHER shape. When the breasts are part of the same body mesh as the chest, "
                                      "there is no second shape for them to rest on. To make them sit ON the body you need a separate "
                                      "collision mesh for the torso (a 'virtual body' proxy), which has to be added to the body's .nif "
                                      "in Outfit Studio - this tool can't create meshes. What you CAN do here: let them collide with other "
                                      "shapes (other characters, clothing, hair, virtual bodies) using the list below.");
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
                    Edit().extraShapes.push_back({ name });
                    g_changed = true;
                    extraNames.push_back(name);
                    Tuner::InspectShapes(extraNames, g_channel);
                }
                EndDisabled();
                if (taken && !name.empty()) {
                    SameLine();
                    TextDisabled("%s", "already a shape");
                }
                HelpMarker("Mesh name", "The name of the mesh (shape) exactly as it appears in Outfit Studio's mesh list or NifSkope. "
                                        "Capital letters matter. It also becomes the mesh's collision tag, so it shows up in the list below.");
            }

            // ---------------- who touches whom ----------------
            if (shapes.size() >= 2) {
                SeparatorText("Who touches whom");
                static std::string chosen[Tuner::kChannels];
                auto&              pick = chosen[g_channel];
                auto               current = std::ranges::find_if(shapes, [&](const auto& s2) { return s2.name == pick; });
                if (current == shapes.end()) {
                    // start with your own mesh (the last one) if there is one
                    current = extraNames.empty() ? shapes.begin() : std::prev(shapes.end());
                    pick = current->name;
                }
                Label("Shape", 8.0f);
                if (BeginCombo("##touchShape", pick.c_str())) {
                    for (auto it = shapes.begin(); it != shapes.end(); ++it) {
                        if (Selectable(it->name.c_str(), it == current)) {
                            current = it;
                            pick = it->name;
                        }
                    }
                    EndCombo();
                }
                HelpMarker("Who touches whom",
                    "Pick a shape, then tick everything it should bump into. Unticked = they pass through each other. "
                    "It changes the rules of both shapes at once, so it's the same from either side.\n\n"
                    "EXAMPLE: VirtualTorso with only 3BCA_Breast ticked = a chest wall for the breasts that leaves everything else alone.\n\n"
                    "Greyed out: two fixed shapes can never collide, so a tick would do nothing.");

                // does anything in this shape move by physics? (unknown counts as yes)
                auto moves = [&](const std::string& a_name) {
                    for (const auto& r : a_snap.shapeReports) {
                        if (SameTag(r.name, a_name) && r.found) {
                            return r.moves;
                        }
                    }
                    return true;
                };
                auto touches = [&](const PhysicsXml::ShapeInfo& a_a, const PhysicsXml::ShapeInfo& a_b) {
                    return Lets(a_a, TuneOf(a_a.name), a_b) && Lets(a_b, TuneOf(a_b.name), a_a);
                };
                auto setPair = [&](const PhysicsXml::ShapeInfo& a_a, const PhysicsXml::ShapeInfo& a_b, bool a_on) {
                    SetLets(a_a, a_b, a_on);
                    SetLets(a_b, a_a, a_on);
                    g_changed = true;
                };
                auto usable = [&](const PhysicsXml::ShapeInfo& a_other) {
                    return a_other.canCollideTags.empty() && current->canCollideTags.empty() && (moves(current->name) || moves(a_other.name));
                };

                Text("%s touches:", pick.c_str());
                SameLine();
                if (SmallButton("Nothing")) {
                    for (const auto& other : shapes) {
                        if (other.name != pick && usable(other) && touches(*current, other)) {
                            setPair(*current, other, false);
                        }
                    }
                }
                Flow flow;
                for (const auto& other : shapes) {
                    if (other.name == pick) {
                        continue;  // a shape never collides with itself
                    }
                    flow.Next(other.name.c_str());
                    PushID(other.name.c_str());
                    const bool ok = usable(other);
                    bool       on = ok && touches(*current, other);
                    BeginDisabled(!ok);
                    if (Checkbox(other.name.c_str(), &on)) {
                        setPair(*current, other, on);
                    }
                    EndDisabled();
                    PopID();
                }
                TextDisabled("%s", "Shapes with the same tag are switched together. If a pair starts shaking, raise 'Sink-in allowed' on it, or untick it.");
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
                    auto it = std::ranges::find_if(Edit().extraShapes, [&](const ExtraShape& e) { return SameTag(e.mesh, shape.name); });
                    if (it != Edit().extraShapes.end()) {
                        const BodySize::ShapeReport* report = nullptr;
                        for (const auto& r : a_snap.shapeReports) {
                            if (SameTag(r.name, shape.name)) {
                                report = &r;
                            }
                        }
                        bool problem = false;
                        if (report && !report->found) {
                            problem = true;
                            TextColored(kRed, "%s", "1) Not found on your character. Check the exact name (capital letters), and that you built it in BodySlide.");
                        }
                        if (report && report->found && report->itemChecked && !report->inItem) {
                            problem = true;
                            TextColored(kRed, "%s", "WRONG FILE: the mesh is on your character, but not inside the physics item, so SMP can't see it "
                                                    "(it is probably in your body). Put it into this file instead:");
                            TextColored(kYellow, "meshes\\%s", a_snap.physicsModel.c_str());
                            TextDisabled("%s", "In BodySlide, pick the project whose output path (bottom of the window) shows that file. See guide step 2.");
                        }
                        if (report && report->moves) {
                            problem = true;
                            std::string bones;
                            for (const auto& b : report->movingBones) {
                                bones += (bones.empty() ? "" : ", ") + b;
                            }
                            TextColored(kRed, "%s", "It still follows bones that move by physics. In Outfit Studio, remove THESE bones from this mesh "
                                                    "(guide step 5):");
                            PushTextWrapPos(0.0f);
                            TextColored(kYellow, "%s", bones.c_str());
                            PopTextWrapPos();
                        }
                        if (report && !problem) {
                            TextColored(kGreen, "%s", "Found inside the physics item and fixed to the skeleton. Good.");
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
                            Edit().extraShapes.erase(it);
                            Edit().shapes.erase(name);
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
                Edit().shapes.clear();
                g_changed = true;
            }
        }

        // ---------------- XML editor: single values ----------------
        void XmlTab(const PhysicsXml::File& a_file)
        {
            static int  bone[Tuner::kChannels]{};
            static int  spring[Tuner::kChannels]{};
            static bool springs[Tuner::kChannels]{};
            static char filter[48] = "";
            auto&       raw = Edit().raw;

            TextWrapped("%s", "For experts: every number of every bone and spring in your physics file. A value you type here is used exactly as it is, "
                              "on top of all sliders. Your file on disk stays untouched.");
            if (!raw.empty()) {
                TextColored(kYellow, "%d single values are changed.", static_cast<int>(raw.size()));
                SameLine();
                if (SmallButton("Put all back")) {
                    raw.clear();
                    g_changed = true;
                }
            }
            int kind = springs[g_channel] ? 1 : 0;
            RadioButton("Bones", &kind, 0);
            SameLine();
            RadioButton("Springs", &kind, 1);
            springs[g_channel] = kind == 1;
            SameLine(0.0f, GetFontSize() * 2.0f);
            SetNextItemWidth(GetFontSize() * 10.0f);
            InputText("Search", filter, sizeof(filter), 0, nullptr, nullptr);

            const auto  count = static_cast<int>(kind ? a_file.springs.size() : a_file.bones.size());
            if (count == 0) {
                TextDisabled("%s", "Nothing of this kind in your file.");
                return;
            }
            auto&       selected = kind ? spring[g_channel] : bone[g_channel];
            selected = std::clamp(selected, 0, count - 1);
            auto nameOf = [&](int i) {
                return kind ? std::format("{}. {} -> {}", i + 1, a_file.springs[i].bodyB, a_file.springs[i].bodyA) :
                              std::format("{}{}", a_file.bones[i].name, a_file.bones[i].dynamic ? "" : "  (fixed)");
            };
            const auto needle = LowerCopy(Trim(filter));
            Label(kind ? "Spring" : "Bone", 8.0f);
            if (BeginCombo("##which", nameOf(selected).c_str())) {
                for (int i = 0; i < count; ++i) {
                    const auto name = nameOf(i);
                    if (!needle.empty() && LowerCopy(name).find(needle) == std::string::npos) {
                        continue;
                    }
                    PushID(i);
                    if (Selectable(name.c_str(), i == selected)) {
                        selected = i;
                    }
                    PopID();
                }
                EndCombo();
            }
            HelpMarker("Bones and springs",
                "BONE: a point that moves the skin around it. Fixed bones follow your skeleton and don't move by physics.\n"
                "SPRING: ties a moving bone (right) to another bone (left): how far it may go and how strongly it's pulled back.\n\n"
                "Type in Search to shorten the list, for example 'breast' or 'L '.");

            const auto values = kind ? PhysicsXml::SpringValues(a_file, selected) : PhysicsXml::BoneValues(a_file, selected);
            if (BeginTable("##values", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                TableSetupColumn("Value");
                TableSetupColumn("In your file");
                TableSetupColumn("Yours");
                TableSetupColumn("");
                TableHeadersRow();
                for (const auto& v : values) {
                    PushID(v.key.c_str());
                    TableNextRow();
                    TableNextColumn();
                    AlignTextToFramePadding();
                    Text("%s", v.label.c_str());
                    TableNextColumn();
                    TextDisabled("%.6g", v.value);
                    TableNextColumn();
                    auto  it = raw.find(v.key);
                    float shown = it != raw.end() ? it->second : v.value;
                    SetNextItemWidth(-1.0f);
                    if (InputFloat("##v", &shown, 0.0f, 0.0f, "%.5g", 0)) {
                        raw[v.key] = shown;
                    }
                    if (IsItemDeactivatedAfterEdit()) {
                        g_changed = true;
                    }
                    TableNextColumn();
                    if (raw.contains(v.key) && SmallButton("Undo")) {
                        raw.erase(v.key);
                        g_changed = true;
                    }
                    PopID();
                }
                EndTable();
            }
            TextDisabled("%s", "gravity-factor only works from 0 to 1. Changing the frame or 'basis' values can fling parts away: Undo fixes it.");
        }

        // the tabs of one physics file: parts, collision, XML
        void FileTabs(const Tuner::Snapshot& a_snap, const Tuner::View& a_view)
        {
            for (int i = 0; i < kPartCount; ++i) {
                const auto& info = a_view.file->parts[i];
                if (info.bones == 0) {
                    continue;
                }
                if (BeginTabItem(PartName(static_cast<Part>(i)), nullptr, 0)) {
                    PushID(i);
                    PartTab(static_cast<Part>(i), info, a_snap, a_view);
                    PopID();
                    EndTabItem();
                }
            }
            if (!a_view.file->shapes.empty() && BeginTabItem("Collision", nullptr, 0)) {
                CollisionTab(*a_view.file, a_view);
                EndTabItem();
            }
        }

        void   StatusLine(const Tuner::View& a_view);
        double SecondsNow();

        // ---------------- SOFTBODY ----------------
        void SoftbodyTab(const Tuner::Snapshot& a_snap)
        {
            const auto& view = a_snap.soft;
            if (!view.file) {
                Spacing();
                TextColored(kYellow, "SOFTBODY is installed (%s), but its body isn't on your character right now.", a_snap.softPlugin.c_str());
                TextWrapped("%s", "Switch it on in SOFTBODY's own menu (MCM). As soon as its physics is on your character, its settings open here by themselves - "
                                  "that can take up to 15 seconds.");
                if (Button("Look now")) {
                    Tuner::Rescan();
                }
                return;
            }
            g_channel = Tuner::kSoftbody;
            g_overlayFile = view.file;
            g_overlayAddon = view.addonID;
            StatusLine(view);
            TextDisabled("%s", "SOFTBODY builds each part from many small bones instead of one or three. The sliders change all of them together, "
                               "so its soft look stays. These values are saved separately from your normal body.");
            if (BeginTabBar("##softparts", 0)) {
                FileTabs(a_snap, view);
                if (BeginTabItem("XML editor", nullptr, 0)) {
                    XmlTab(*view.file);
                    EndTabItem();
                }
                EndTabBar();
            }
            g_softChanged = g_changed;
            g_changed = false;
            g_channel = Tuner::kBody;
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
            g_overlayPart = static_cast<int>(Part::Breasts);  // the part this tab changes most
            TextWrapped("%s", "Bigger body parts get heavier, smaller ones lighter, measured in millilitres on your real body in game.");
            Spacing();

            if (Checkbox("Scale weight with real size", &g_working.size.enabled)) {
                g_changed = true;
            }
            HelpMarker(kSizeHelp.label, kSizeHelp.text);

            BeginDisabled(!g_working.size.enabled);
            Label(kEffectHelp.label, 10.5f);
            SliderFloat("##sizeEffect", &g_working.size.effect, 0.0f, 2.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(kEffectHelp.label, kEffectHelp.text);
            Label(kHeavyHelp.label, 10.5f);
            SliderFloat("##sizeHeavy", &g_working.size.heavy, 0.0f, 2.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(kHeavyHelp.label, kHeavyHelp.text);
            Label(kSwingHelp.label, 10.5f);
            SliderFloat("##sizeSwing", &g_working.size.swing, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (IsItemDeactivatedAfterEdit()) {
                g_changed = true;
            }
            HelpMarker(kSwingHelp.label, kSwingHelp.text);
            auto slider = [](const Help& a_help, const char* a_id, float& a_value, float a_max) {
                Label(a_help.label, 10.5f);
                SliderFloat(a_id, &a_value, 0.0f, a_max, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                if (IsItemDeactivatedAfterEdit()) {
                    g_changed = true;
                }
                HelpMarker(a_help.label, a_help.text);
            };
            auto& size = g_working.size;
            slider(kAfterHelp, "##sizeAfter", size.after, 1.0f);

            SeparatorText("Breast shape while hanging");
            auto style = [&](const char* a_name, float a_tilt, float a_sink) {
                if (Button(a_name)) {
                    size.tilt = a_tilt;
                    size.sink = a_sink;
                    g_changed = true;
                }
                SameLine();
            };
            style("Tilt", 1.3f, 0.2f);
            style("Mixed", 1.0f, 1.0f);
            style("Slide down", 0.2f, 2.0f);
            HelpMarker("Tilt, Mixed, Slide down",
                "WHAT IT IS\nThree starting points for the two sliders below.\n\n"
                "TILT: turns down and keeps its shape.\n"
                "MIXED: mostly turns, slides a little.\n"
                "SLIDE DOWN: keeps its angle and moves down. That stretches the skin above and looks flatter.");
            slider(kTiltHelp, "##sizeTilt", size.tilt, 2.0f);
            slider(kSinkHelp, "##sizeSink", size.sink, 2.0f);

            SeparatorText("Fine tuning, breasts");
            slider(kSideHelp, "##sizeSide", size.side, 2.0f);
            slider(kFrontHelp, "##sizeFront", size.front, 2.0f);
            slider(kPressHelp, "##sizePress", size.press, 1.0f);
            slider(kClearHelp, "##sizeClear", size.clear, 2.0f);
            slider(kStretchHelp, "##sizeStretch", size.stretch, 2.0f);

            SeparatorText("Extra forces (FSMP plugin interface)");
            auto& options = Settings::Get();
            if (!Forces::Connected()) {
                TextColored(kYellow, "Not available: %s", Forces::Status().c_str());
            } else {
                if (Checkbox("Use extra forces", &options.pluginForces)) {
                    options.Save();
                    g_changed = true;
                }
                HelpMarker("Use extra forces",
                    "WHAT IT IS\nFSMP lets other plugins push on the physics while it runs. With this on:\n"
                    "- the two sliders below work,\n"
                    "- Heaviness, Tilt, Sink and Keep off body show while you drag them, without restarting the physics.\n\n"
                    "If the game crashes or the body goes wild since you use it, switch it off. Everything else keeps working.");
                BeginDisabled(!options.pluginForces);
                slider(kBrakeHelp, "##sizeBrake", size.brake, 1.0f);
                slider(kRibsHelp, "##sizeRibs", size.ribs, 1.5f);
                EndDisabled();
                if (options.pluginForces) {
                    TextDisabled("Pushing on %d bones right now.", Forces::Working());
                }
            }
            if (Button("Reset all sliders on this tab")) {
                const bool enabled = size.enabled;
                size = SizeTune{};
                size.enabled = enabled;
                g_changed = true;
            }
            EndDisabled();
            // while you drag: show it with plugin forces
            {
                static SizeTune shown{};
                if (g_working.size != shown) {
                    shown = g_working.size;
                    if (!g_changed && Settings::Get().livePreview) {
                        Tuner::Preview(g_working);
                    }
                }
            }
            // this tab saves itself: it's one simple set of values, and it kept getting lost
            if (auto& settings = Settings::Get(); g_changed && g_working.size != settings.saved.size) {
                settings.saved.size = g_working.size;
                settings.softbody.size = g_working.size;
                settings.Save();
                Tuner::SetSaved(settings.saved, settings.softbody);
                Npcs::Update(settings.saved, settings.npcMax);
            }
            TextDisabled("%s", "This tab saves by itself.");
            if (g_working.size.enabled && a_snap.hasMeasured) {
                if (a_snap.support.empty()) {
                    TextColored(kGreen, "%s", "Breast support: full (soft above, firm below)");
                } else {
                    TextColored(kYellow, "Breast support: simple, because %s", a_snap.support.c_str());
                }
                HelpMarker("Breast support",
                    "WHAT IT IS\nA real breast is held by two things: soft tissue while it rises, and tight skin and ligaments when it drops "
                    "(measured: about 9x as stiff). That is what makes it look heavy.\n\n"
                    "FULL: the tuner uses an empty bone of your skeleton to copy that.\n"
                    "SIMPLE: that bone isn't available, so a springy stop does the firm part. Running looks almost the same, but hard landings "
                    "don't sink in as far.");
            }

            Spacing();
            if (!a_snap.hasMeasured) {
                TextWrapped("%s", "Not measured yet. Press Measure now.");
            } else if (BeginTable("##sizes", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                TableSetupColumn("Part (both sides)");
                TableSetupColumn("Yours");
                TableSetupColumn("Normal (ml)");
                TableSetupColumn("Size");
                TableSetupColumn("Effect");
                TableHeadersRow();
                static BodySize::Sizes editing{};
                static int             editingRow = -1;
                for (int i = 0; i < kPartCount; ++i) {
                    if (a_snap.measured[i] <= 0.0) {
                        continue;
                    }
                    PushID(i);
                    TableNextRow();
                    TableNextColumn();
                    AlignTextToFramePadding();
                    Text("%s", PartName(static_cast<Part>(i)));
                    TableNextColumn();
                    Text("%.0f ml", a_snap.measured[i]);
                    TableNextColumn();
                    if (editingRow != i) {
                        editing[i] = a_snap.normal[i];
                    }
                    float normal = static_cast<float>(editing[i]);
                    SetNextItemWidth(-1.0f);
                    if (InputFloat("##normal", &normal, 0.0f, 0.0f, "%.0f", 0)) {
                        editing[i] = normal;
                        editingRow = i;
                    }
                    if (IsItemDeactivatedAfterEdit()) {
                        auto all = a_snap.normal;
                        all[i] = std::clamp(editing[i], 1.0, 100000.0);
                        Tuner::SetNormalSize(all);
                        editingRow = -1;
                        g_changed = g_working.size.enabled;
                    }
                    TableNextColumn();
                    Text("x%.2f", a_snap.scale.ratio[i]);
                    TableNextColumn();
                    if (g_working.size.enabled) {
                        Text("weight x%.2f, room x%.2f", a_snap.scale.mass[i], a_snap.scale.room[i]);
                    } else {
                        TextDisabled("%s", "off");
                    }
                    PopID();
                }
                EndTable();
                TextDisabled("%s", "Measured on the skin you see. If you wear clothes that replace the body, the clothes are measured. "
                                   "Weight and room are multiplied with your sliders.");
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
                    settings.softbody = g_soft;
                    Tuner::SetSaved(settings.saved, settings.softbody);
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
                Overlay::Want({});
                return;
            }
            Overlay::Want({ g_overlayFile, g_overlayPart, g_overlayAddon, g_overlayAxes, settings.highlightStyle == 0 });
            auto* io = GetIO();
            auto* list = GetBackgroundDrawList();  // behind the menu window, over the game
            if (!io || !list) {
                return;
            }
            const float W = io->DisplaySize.x;
            const float H = io->DisplaySize.y;
            const ImU32 axisColor[3] = { IM_COL32(255, 80, 80, 255), IM_COL32(90, 230, 90, 255), IM_COL32(110, 160, 255, 255) };
            const char* axisName[3] = { "X", "Y", "Z" };
            // the part's real skin: stronger color = the physics bones hold more of it
            const auto flags = list->Flags;
            list->Flags = 0;  // no smoothed edges between the painted triangles, they'd show as a net
            for (const auto& t : Overlay::Triangles()) {
                const float w = (t.corner[0].weight + t.corner[1].weight + t.corner[2].weight) / 3.0f;
                const ImU32 color = IM_COL32(255, static_cast<int>(210 - 90 * w), static_cast<int>(120 - 80 * w), static_cast<int>(25 + 105 * w));
                Draw::AddTriangleFilled(list, ImVec2{ t.corner[0].x * W, t.corner[0].y * H }, ImVec2{ t.corner[1].x * W, t.corner[1].y * H },
                    ImVec2{ t.corner[2].x * W, t.corner[2].y * H }, color);
            }
            list->Flags = flags;
            for (const auto& point : Overlay::Points()) {
                const int alpha = static_cast<int>(60 + 170 * point.weight);
                Draw::AddCircleFilled(list, ImVec2{ point.x * W, point.y * H }, 2.0f, IM_COL32(255, 165, 60, alpha), 6);
            }
            if (!settings.showBones && !g_overlayAxes) {
                return;
            }
            const auto markers = Overlay::Markers();
            const bool names = markers.size() <= 8;  // SOFTBODY has dozens: names would cover everything
            const float size = names ? 5.0f : 2.5f;
            for (const auto& m : markers) {
                const ImVec2 p{ m.x * W, m.y * H };
                if (m.hasAxes && (names || &m == &markers.front())) {
                    for (int i = 0; i < 3; ++i) {
                        if (!m.axisVisible[i]) {
                            continue;
                        }
                        const ImVec2 e{ m.axis[i][0] * W, m.axis[i][1] * H };
                        Draw::AddLine(list, p, e, axisColor[i], 2.5f);
                        Draw::AddText(list, ImVec2{ e.x + 3, e.y - 7 }, axisColor[i], axisName[i], nullptr);
                    }
                }
                Draw::AddCircleFilled(list, p, size, IM_COL32(255, 255, 255, 230), 16);
                Draw::AddCircle(list, p, size + 1.5f, IM_COL32(0, 0, 0, 200), 16, 1.5f);
                if (names && !m.hasAxes) {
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
            g_soft = settings.softbody;
            g_cbpc = settings.cbpc;
            g_comparing = false;
            Tuner::SetNormalSize(settings.sizeNormal);
            Tuner::SetMode(settings.mode, settings.saved, settings.softbody);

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
                copy.softbody = g_soft;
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
                "WHAT IT IS\nPaints the real skin of the part you're editing on your character, and it follows every movement. Stronger color = "
                "the physics bones hold more of that skin. White points are the bones. With Advanced open you also see the X (red), Y (green) "
                "and Z (blue) arrows.\n\nUse third person and move the menu window aside.");
            if (settings.showOnBody) {
                Indent(GetFontSize() * 1.5f);
                bool changed = RadioButton("Painted skin", &settings.highlightStyle, 0);
                SameLine();
                changed |= RadioButton("Dots", &settings.highlightStyle, 1);
                SameLine();
                changed |= Checkbox("Bones", &settings.showBones);
                Unindent(GetFontSize() * 1.5f);
                if (changed) {
                    settings.Save();
                }
            }

            SeparatorText("Record movement");
            if (Frame::Ready()) {
                if (Button("Record my movement (20 s)")) {
                    Frame::StartRecording(4.0f, 20.0f, "motion");
                }
                if (Checkbox("Record by itself after I change the physics", &settings.autoRecord)) {
                    settings.Save();
                }
                HelpMarker("Record my movement",
                    "WHAT IT IS\nSaves how your character and the physics bones really move, frame by frame. With that file the physics can be "
                    "replayed and checked outside the game.\n\n"
                    "HOW\nPress it, close the menu (you have 4 seconds), then walk, run, stop, jump and bend over for 20 seconds. With \"by itself\" on, it starts "
                    "when you begin to run after changing something.\n\n"
                    "The files stay on your computer. Nothing is sent anywhere.\n\n"
                    "The files go to Documents\\My Games\\Skyrim Special Edition\\SKSE: BodyPhysicsTuner_motion.csv and .xml. "
                    "In RaceMenu with live physics a short recording is made by itself (BodyPhysicsTuner_racemenu.csv).");
                if (const auto status = Frame::RecordingStatus(); !status.empty()) {
                    TextDisabled("%s", status.c_str());
                }
            } else {
                TextDisabled("%s", "Not available on this game version.");
            }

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
                "WHY NOTHING MOVES IN RACEMENU\nRaceMenu pauses the game, and FSMP stops all physics while the game is paused.\n\n"
                "THIS OPTION hides the pause from FSMP only. The game really stays paused, but the physics keeps running, so you see "
                "it while you edit. Turning your character works the way it does without this option.\n\n"
                "It stops while the console, a message box or a loading screen is open. You can switch it on and off while RaceMenu is open.\n\n"
                "The weight follows your sliders: about a second after you let go, your body is measured again.\n\n"
                "If no bone moves for a few seconds, the tuner un-pauses the game by itself (the older way). Then your character may refuse to turn.\n\n"
                "It is experimental: if RaceMenu misbehaves or crashes, turn it off.");
            if (a_snap.raceMenuOpen) {
                TextColored(a_snap.raceMenuLive ? kGreen : kYellow, "%s", a_snap.raceMenuLive ? "Physics is running in RaceMenu right now." : "Physics is paused in RaceMenu right now.");
                if (a_snap.raceMenuLive && a_snap.racePauses > 1) {
                    TextDisabled("Another mod keeps pausing it (%d times in the last 5 seconds). I keep removing that.", a_snap.racePauses);
                }
            }
            HelpMarker("RaceMenu",
                "WHAT IT IS\nRaceMenu rebuilds your character every time you move a slider there, and that puts back the original physics file.\n\n"
                "PAUSE: the tuner stays out of RaceMenu and puts your tuning back after you close it (after the delay below).\n"
                "KEEP ON: the tuner checks every second while RaceMenu is open; when RaceMenu has reset the physics, it waits the "
                "delay below (so RaceMenu and other mods can finish) and then puts your tuning back. If it gets reset again and again, "
                "it waits longer each time, so the physics isn't restarted constantly.\n\n"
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

            SeparatorText("Other physics mods");
            Text("%s", "SOFTBODY:");
            SameLine();
            if (a_snap.soft.file) {
                TextColored(kGreen, "%s", "on your character - it has its own tab");
            } else if (!a_snap.softPlugin.empty()) {
                TextColored(kYellow, "installed (%s), not on your character", a_snap.softPlugin.c_str());
            } else {
                TextDisabled("%s", "not in your load order");
            }
            Text("%s", "Shape Physics:");
            SameLine();
            if (a_snap.shapePhysics.empty()) {
                TextDisabled("%s", "not in your load order");
            } else {
                TextColored(kYellow, "%s", "installed");
                HelpMarker("Shape Physics", "This mod also picks physics files from your body shape. Two mods can't both decide: if it switches your body to one of "
                                            "its files, the tuner takes that file as the new starting point and puts your values on top. If the two keep fighting, a red "
                                            "message appears at the top - then choose a fixed preset in Shape Physics or turn it off for your character.");
            }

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

        double SecondsNow();

        // colored dot + status text + "applied ... ago" + the list of changes, for one physics file
        void StatusLine(const Tuner::View& a_view)
        {
            const ImVec4 lightColor = a_view.light == Tuner::Light::Good ? kGreen :
                                      a_view.light == Tuner::Light::Busy ? kYellow :
                                      a_view.light == Tuner::Light::Problem ? kRed : kGrey;
            ImVec2 at{};
            GetCursorScreenPos(&at);
            const float size = GetFontSize();
            const auto  dot = IM_COL32(static_cast<int>(lightColor.x * 255), static_cast<int>(lightColor.y * 255), static_cast<int>(lightColor.z * 255), 255);
            Draw::AddCircleFilled(GetWindowDrawList(), ImVec2{ at.x + size * 0.5f, at.y + size * 0.55f }, size * 0.35f, dot, 16);
            Dummy(ImVec2{ size, size });
            SameLine();
            TextWrapped("%s", a_view.status.c_str());
            if (a_view.tuningActive && a_view.lastApplySeconds > 0.0) {
                const int  ago = static_cast<int>(SecondsNow() - a_view.lastApplySeconds);
                const auto when = ago < 2 ? std::string("just now") : (ago < 120 ? std::format("{} s ago", ago) : std::format("{} min ago", ago / 60));
                PushID(a_view.sourcePath.c_str());
                const auto title = std::format("Applied {}: {} values differ from the original file###changed", when, a_view.lastChangedValues);
                if (TreeNode(title.c_str())) {
                    BeginChild("##changes", ImVec2{ 0, GetFontSize() * 9.0f }, ImGuiChildFlags_Border, 0);
                    for (const auto& line : a_view.lastChanges) {
                        TextUnformatted(line.c_str());
                    }
                    if (static_cast<int>(a_view.lastChanges.size()) < a_view.lastChangedValues) {
                        TextDisabled("...and %d more", a_view.lastChangedValues - static_cast<int>(a_view.lastChanges.size()));
                    }
                    EndChild();
                    TreePop();
                }
                PopID();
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
            g_overlayAddon = snap.addonID;
            g_channel = Tuner::kBody;
            g_softChanged = false;
            {
                static double last = 0.0;
                const double  now = SecondsNow();
                if (last > 0.0 && now - last < 0.5 && now - last > 0.001) {
                    Tuner::ReportFps(static_cast<float>(1.0 / (now - last)));
                }
                last = now;
            }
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

            StatusLine(snap);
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
                Tuner::SetMode(settings.mode, settings.saved, settings.softbody);
            }

            Separator();

            if (snap.paused) {
                TextColored(kYellow, "%s", "Paused while RaceMenu is open. Your tuning comes back after you close it. (Settings tab: you can keep it on in RaceMenu.)");
                return;
            }
            if (!snap.file && !snap.soft.file) {
                TextWrapped("%s", "Load a save to start. If your character is loaded and nothing shows up, turn on your body's SMP physics and press Rescan.");
            }

            if (BeginTabBar("##parts", 0)) {
                if (snap.file) {
                    FileTabs(snap, snap);
                }
                if ((snap.soft.file || !snap.softPlugin.empty()) && BeginTabItem("SOFTBODY", nullptr, 0)) {
                    SoftbodyTab(snap);
                    EndTabItem();
                }
                if (snap.file || snap.soft.file) {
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
                if (snap.file && BeginTabItem("XML editor", nullptr, 0)) {
                    XmlTab(*snap.file);
                    EndTabItem();
                }
                if (BeginTabItem("Settings", nullptr, 0)) {
                    SettingsTab(snap);
                    EndTabItem();
                }
                EndTabBar();
            }

            if (!snap.file && !snap.soft.file) {
                return;
            }

            // real size is one switch for both files
            if (g_soft.size != g_working.size) {
                g_soft.size = g_working.size;
                g_softChanged = true;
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

            const bool unsaved = g_working != settings.saved || g_soft != settings.softbody;
            if (!settings.livePreview) {
                SameLine();
                if (Button("Apply")) {
                    g_comparing = false;
                    Tuner::ApplyBoth(g_working, g_soft);
                }
            }
            SameLine();
            if (Button("Save")) {
                settings.saved = g_working;
                settings.softbody = g_soft;
                settings.Save();
                Tuner::SetSaved(settings.saved, settings.softbody);
                Npcs::Update(settings.saved, settings.npcMax);
            }
            SetItemTooltip("%s", "Keep these values. With \"On my character\" they are put on automatically from now on. Tuned NPCs update too.");
            SameLine();
            BeginDisabled(!unsaved);
            if (Button("Undo changes")) {
                g_working = settings.saved;
                g_soft = settings.softbody;
                g_changed = g_softChanged = true;
            }
            EndDisabled();
            SetItemTooltip("%s", "Go back to your last saved values.");
            SameLine();
            if (Button(g_comparing ? "Back to my tuning" : "Compare with original")) {
                g_comparing = !g_comparing;
                if (g_comparing) {
                    Tuner::ShowOriginal();
                } else {
                    Tuner::ApplyBoth(g_working, g_soft);
                }
            }
            SetItemTooltip("%s", "Switch between the file's original physics and your tuning to see the difference.");

            if (unsaved) {
                TextColored(kYellow, "%s", "Not saved yet: these changes are gone when you close the game. Press Save to keep them.");
            }
            TextDisabled("Body Physics Tuner %s - right-click a slider for your own range, Ctrl+click to type a number.", kVersion);

            if ((g_changed || g_softChanged) && settings.livePreview) {
                if (g_comparing) {  // you changed something while looking at the original: show your tuning again
                    g_comparing = false;
                    g_changed = g_softChanged = true;
                }
                if (g_changed) {
                    Tuner::Apply(g_working, Tuner::kBody);
                }
                if (g_softChanged) {
                    Tuner::Apply(g_soft, Tuner::kSoftbody);
                }
            }
        }
    }

    void LoadFromSettings()
    {
        g_working = Settings::Get().saved;
        g_soft = Settings::Get().softbody;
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
