#pragma once
#include <cstdint>

// ============================================================================
// Verified UTF-8 Glyph Constants for Lucide (ISC) & PromptFont (SIL OFL)
// Loaded into GTA5UIKit's ImGui font atlas from icons/lucide.ttf & icons/promptfont.ttf
// ============================================================================
namespace icons {

// --- Lucide UI Icons (lucide.ttf, PUA 0xE000..0xE6FF) ---
namespace lucide {
    constexpr const char* kHeart       = "\xEE\x83\xB2"; // U+E0F2 heart
    constexpr const char* kShield      = "\xEE\x85\x98"; // U+E158 shield
    constexpr const char* kWind        = "\xEE\x86\xB0"; // U+E1B0 wind (lungs/breath)
    constexpr const char* kClock       = "\xEE\x82\x87"; // U+E087 clock
    constexpr const char* kDollar      = "\xEE\x82\xB1"; // U+E0B1 dollar-sign
    constexpr const char* kPhone       = "\xEE\x84\xB3"; // U+E133 phone
    constexpr const char* kWrench      = "\xEE\x86\xB1"; // U+E1B1 wrench
    constexpr const char* kCar         = "\xEE\x87\x95"; // U+E1D5 car
    constexpr const char* kCrosshair   = "\xEE\x82\xAC"; // U+E0AC crosshair (weapon)
    constexpr const char* kLock        = "\xEE\x84\x8B"; // U+E10B lock
    constexpr const char* kCheck       = "\xEE\x81\xAC"; // U+E06C check
    constexpr const char* kWarning     = "\xEE\x86\x93"; // U+E193 triangle-alert
    constexpr const char* kCamera      = "\xEE\x81\xA4"; // U+E064 camera
    constexpr const char* kReset       = "\xEE\x85\x88"; // U+E148 rotate-ccw
    constexpr const char* kGlobe       = "\xEE\x83\xA8"; // U+E0E8 globe
    constexpr const char* kFolder      = "\xEE\x83\x97"; // U+E0D7 folder
    constexpr const char* kSliders     = "\xEE\x8A\x9A"; // U+E29A sliders-horizontal
    constexpr const char* kPower       = "\xEE\x85\x80"; // U+E140 power
    constexpr const char* kStar        = "\xEE\x85\xB6"; // U+E176 star
    constexpr const char* kArrowUD     = "\xEE\x8D\xBD"; // U+E37D arrow-up-down
    constexpr const char* kArrowLR     = "\xEE\x89\x8A"; // U+E24A arrow-left-right
    constexpr const char* kGamepad     = "\xEE\x83\x9F"; // U+E0DF gamepad-2
    constexpr const char* kKeyboard    = "\xEE\x8A\x84"; // U+E284 keyboard
    constexpr const char* kMouse       = "\xEE\x8A\x8E"; // U+E28E mouse
    constexpr const char* kPlus        = "\xEE\x84\xBD"; // U+E13D plus
    constexpr const char* kTrash       = "\xEE\x86\x8E"; // U+E18E trash-2
    constexpr const char* kCloseX      = "\xEE\x86\xB2"; // U+E1B2 x
    constexpr const char* kPlane       = "\xEE\x87\x9E"; // U+E1DE plane
    constexpr const char* kBike        = "\xEE\x87\x92"; // U+E1D2 bike
    constexpr const char* kUser        = "\xEE\x86\x9F"; // U+E19F user
    constexpr const char* kLayoutGrid  = "\xEE\x83\xBF"; // U+E0FF layout-grid
    constexpr const char* kSettings    = "\xEE\x85\x94"; // U+E154 settings
    constexpr const char* kCommand     = "\xEE\x82\x9A"; // U+E09A command
    constexpr const char* kCog         = "\xEE\x8C\x8B"; // U+E30B cog (transmission / gear)
    constexpr const char* kGauge       = "\xEE\x86\xBF"; // U+E1BF gauge (engine / speed)
    constexpr const char* kDisc        = "\xEE\x82\xAF"; // U+E0AF disc (brakes / wheels / tires)
    constexpr const char* kZap         = "\xEE\x86\xB4"; // U+E1B4 zap (turbo / boost)
    constexpr const char* kFlame       = "\xEE\x83\x92"; // U+E0D2 flame (exhaust / nitro)
    constexpr const char* kPalette     = "\xEE\x87\x9D"; // U+E1DD palette (paint / theme)
    constexpr const char* kVolume      = "\xEE\x86\xAB"; // U+E1AB volume-2 (audio / horn / radio)
    constexpr const char* kUtensils    = "\xEE\x8B\xB6"; // U+E2F6 utensils (food / restaurant)
    constexpr const char* kShirt       = "\xEE\x87\x8A"; // U+E1CA shirt (wardrobe / clothes)
    constexpr const char* kTrophy      = "\xEE\x8D\xB3"; // U+E373 trophy (rank / unlocks)
    constexpr const char* kEye         = "\xEE\x82\xBA"; // U+E0BA eye (optics / display)
    constexpr const char* kUsers       = "\xEE\x86\xA4"; // U+E1A4 users (contacts / coop)
    constexpr const char* kPackage     = "\xEE\x84\xA9"; // U+E129 package (bodykits / mag / inventory)
    constexpr const char* kTag         = "\xEE\x85\xBF"; // U+E17F tag (plate / price)
    constexpr const char* kSparkles    = "\xEE\x90\x92"; // U+E412 sparkles (decorations / visuals)
    constexpr const char* kStore       = "\xEE\x8F\xA4"; // U+E3E4 store (dealership / shop)
    // Extended Map, Venue & Mission Icons (lucide.ttf)
    constexpr const char* kScissors    = "\xEE\x85\x8E"; // U+E14E scissors
    constexpr const char* kShip        = "\xEE\x8E\xBA"; // U+E3BA ship
    constexpr const char* kHamburger   = "\xEE\x99\xA5"; // U+E665 hamburger
    constexpr const char* kTractor     = "\xEE\x94\x84"; // U+E504 tractor
    constexpr const char* kDrumstick   = "\xEE\x89\x9B"; // U+E25B drumstick
    constexpr const char* kHouse       = "\xEE\x83\xB5"; // U+E0F5 house
    constexpr const char* kSiren       = "\xEE\x8B\xAF"; // U+E2EF siren
    constexpr const char* kSwords      = "\xEE\x8A\xB4"; // U+E2B4 swords
    constexpr const char* kBanknote    = "\xEE\x81\x92"; // U+E052 banknote
    constexpr const char* kHospital    = "\xEE\x97\x98"; // U+E5D8 hospital
    constexpr const char* kDices       = "\xEE\x8B\x85"; // U+E2C5 dices
    constexpr const char* kPizza       = "\xEE\x8D\x94"; // U+E354 pizza
    constexpr const char* kFlag        = "\xEE\x83\x91"; // U+E0D1 flag
    constexpr const char* kSave        = "\xEE\x85\x8D"; // U+E14D save
    constexpr const char* kPenTool     = "\xEE\x84\xB1"; // U+E131 pen-tool
    constexpr const char* kMapPin      = "\xEE\x84\x91"; // U+E111 map-pin
    constexpr const char* kMusic       = "\xEE\x84\xA2"; // U+E122 music
    constexpr const char* kMartini     = "\xEE\x8B\xA3"; // U+E2E3 martini
    constexpr const char* kTruck       = "\xEE\x86\x94"; // U+E194 truck
    constexpr const char* kDumbbell    = "\xEE\x8E\xA1"; // U+E3A1 dumbbell
    constexpr const char* kSprayCan    = "\xEE\x92\x95"; // U+E495 spray-can
    constexpr const char* kSkull       = "\xEE\x88\xA1"; // U+E221 skull
    constexpr const char* kHelpCircle  = "\xEE\x82\x82"; // U+E082 circle-question-mark
    constexpr const char* kDoorOpen    = "\xEE\x8F\x96"; // U+E3D6 door-open
    constexpr const char* kBuilding    = "\xEE\x8A\x90"; // U+E290 building-2
    constexpr const char* kHotel       = "\xEE\x8F\xA2"; // U+E3E2 hotel
    constexpr const char* kLandmark    = "\xEE\x88\xBA"; // U+E23A landmark
    constexpr const char* kTicket      = "\xEE\x88\x8F"; // U+E20F ticket
    constexpr const char* kMotorbike   = "\xEE\x9A\x98"; // U+E698 motorbike
    constexpr const char* kGlasses     = "\xEE\x88\x8D"; // U+E20D glasses
    constexpr const char* kCarFront    = "\xEE\x93\xBD"; // U+E4FD car-front
    constexpr const char* kMic         = "\xEE\x84\x98"; // U+E118 mic
    constexpr const char* kHeadphones  = "\xEE\x83\xB1"; // U+E0F1 headphones
    constexpr const char* kBomb        = "\xEE\x8B\xBF"; // U+E2FF bomb
    constexpr const char* kCrown       = "\xEE\x87\x96"; // U+E1D6 crown
    constexpr const char* kLeaf        = "\xEE\x8B\x9E"; // U+E2DE leaf
    constexpr const char* kBriefcase   = "\xEE\x81\xA2"; // U+E062 briefcase
    constexpr const char* kSpade       = "\xEE\x92\x99"; // U+E499 spade
    constexpr const char* kBot         = "\xEE\x86\xBB"; // U+E1BB bot
    constexpr const char* kTarget      = "\xEE\x86\x80"; // U+E180 target
    constexpr const char* kFuel        = "\xEE\x8A\xAF"; // U+E2AF fuel
    constexpr const char* kShell       = "\xEE\x93\xB7"; // U+E4F7 shell (oysters)
    constexpr const char* kMagnet      = "\xEE\x8A\xB5"; // U+E2B5 magnet (horseshoes)
    constexpr const char* kChevronsUp  = "\xEE\x81\xB4"; // U+E074 chevrons-up (stunt jumps)
    constexpr const char* kBrush       = "\xEE\x87\x93"; // U+E1D3 brush (gang tags)
} // namespace lucide

// --- PromptFont Input Prompts (promptfont.ttf, by Shinmera) ---
namespace prompt {
    // PC Mouse & Keyboard
    constexpr const char* kMouseLmb    = "\xE2\x9F\xB5"; // U+27F5 PF_MOUSE_LEFT
    constexpr const char* kMouseRmb    = "\xE2\x9F\xB6"; // U+27F6 PF_MOUSE_RIGHT
    constexpr const char* kMouseWheel  = "\xE2\x9F\xB2"; // U+27F2 PF_MOUSE_SCROLL_UP_DOWN
    constexpr const char* kMouseDrag   = "\xE2\x9F\xBC"; // U+27FC PF_MOUSE_ANY
    constexpr const char* kKeyEnter    = "\xE2\x90\xAE"; // U+242E PF_KEYBOARD_ENTER
    constexpr const char* kKeyBack     = "\xE2\x90\xAD"; // U+242D PF_KEYBOARD_BACKSPACE
    constexpr const char* kKeyTab      = "\xE2\x90\xAB"; // U+242B PF_KEYBOARD_TAB
    constexpr const char* kKeyDel      = "\xE2\x90\xB7"; // U+2437 PF_KEYBOARD_DELETE

    // Xbox Controller
    constexpr const char* kXboxA       = "\xE2\x87\x93"; // U+21D3 PF_XBOX_A
    constexpr const char* kXboxB       = "\xE2\x87\x92"; // U+21D2 PF_XBOX_B
    constexpr const char* kXboxX       = "\xE2\x87\x90"; // U+21D0 PF_XBOX_X
    constexpr const char* kXboxY       = "\xE2\x87\x91"; // U+21D1 PF_XBOX_Y
    constexpr const char* kXboxLB      = "\xE2\x86\x98"; // U+2198 PF_XBOX_LEFT_SHOULDER
    constexpr const char* kXboxRB      = "\xE2\x86\x99"; // U+2199 PF_XBOX_RIGHT_SHOULDER
    constexpr const char* kXboxLT      = "\xE2\x86\x96"; // U+2196 PF_XBOX_LEFT_TRIGGER
    constexpr const char* kXboxRT      = "\xE2\x86\x97"; // U+2197 PF_XBOX_RIGHT_TRIGGER
    constexpr const char* kXboxView    = "\xE2\x87\xBA"; // U+21FA PF_XBOX_VIEW
    constexpr const char* kXboxMenu    = "\xE2\x87\xBB"; // U+21FB PF_XBOX_MENU

    // PlayStation 4 / 5 Controller
    constexpr const char* kPsCross     = "\xE2\x87\xA3"; // U+21E3 PF_SONY_A (Cross)
    constexpr const char* kPsCircle    = "\xE2\x87\xA2"; // U+21E2 PF_SONY_B (Circle)
    constexpr const char* kPsSquare    = "\xE2\x87\xA0"; // U+21E0 PF_SONY_X (Square)
    constexpr const char* kPsTriangle  = "\xE2\x87\xA1"; // U+21E1 PF_SONY_Y (Triangle)
    constexpr const char* kPsL1        = "\xE2\x86\xB0"; // U+21B0 PF_SONY_LEFT_SHOULDER
    constexpr const char* kPsR1        = "\xE2\x86\xB1"; // U+21B1 PF_SONY_RIGHT_SHOULDER
    constexpr const char* kPsL2        = "\xE2\x86\xB2"; // U+21B2 PF_SONY_LEFT_TRIGGER
    constexpr const char* kPsR2        = "\xE2\x86\xB3"; // U+21B3 PF_SONY_RIGHT_TRIGGER
    constexpr const char* kPsShare     = "\xE2\x87\xA6"; // U+21E6 PF_SONY_SHARE
    constexpr const char* kPsOptions   = "\xE2\x87\xA8"; // U+21E8 PF_SONY_OPTIONS

    // Shared D-Pad & Analog Sticks
    constexpr const char* kDPad        = "\xE2\x87\x8E"; // U+21CE PF_DPAD
    constexpr const char* kDPadUD      = "\xE2\x86\xA3"; // U+21A3 PF_DPAD_UP_DOWN
    constexpr const char* kDPadLR      = "\xE2\x86\xA2"; // U+21A2 PF_DPAD_LEFT_RIGHT
    constexpr const char* kStickL      = "\xE2\x87\x8B"; // U+21CB PF_ANALOG_L
    constexpr const char* kStickR      = "\xE2\x87\x8C"; // U+21CC PF_ANALOG_R
    constexpr const char* kClickL3     = "\xE2\x86\xBA"; // U+21BA PF_ANALOG_L_CLICK
    constexpr const char* kClickR3     = "\xE2\x86\xBB"; // U+21BB PF_ANALOG_R_CLICK
    constexpr const char* kStarFilled  = "\xE2\x98\x85"; // U+2605 PF_ICON_STAR
    constexpr const char* kStarEmpty   = "\xE2\x98\x86"; // U+2606 PF_ICON_EMPTY_STAR
} // namespace prompt

} // namespace icons
