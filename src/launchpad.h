/*
 * launchpad -- a Novation Launchpad Mini MK3 on the front USB-C, with the
 * Alchemy Lab as the USB host.
 *
 * Shared by copy with smack-alchemy, belt-alchemy and seq-alchemy.
 *
 * Version: belt-alchemy usb-keys, 2026-10-02 -- Mark track-page b328b94's
 * copy (identical in Smack and Belt then) plus generic USB-MIDI keyboards
 * (keys:: below) and four hub slots. Copy these six together:
 * launchpad.{h,cpp}, usbh_hub_midi.{h,c}, usb_midi_keys.{h,c} (new; add
 * usb_midi_keys.c to the Makefile's C_SOURCES). A firmware that does not
 * call keys:: just drops what a keyboard plays.
 * Then belt-alchemy hub-unplug, 2026-10-03: the hub driver notices a
 * device unplugged from a hub port (port status read every 100 ms, one
 * watched port at a time) and frees its slot; lp::, xl::, pad:: and keys::
 * release whatever that device held. Same six files. belt-alchemy
 * claude/iphone-screen splits it: launchpad.cpp is the USB host backend,
 * launchpad_core.cpp and launchpad_detail.h the hardware-free rest and the
 * phone's remote backend (ctrl::, keyboard included); copy those too.
 *
 * The Lab's front port has no VBUS (Hermetic: "identical to ... the Daisy
 * itself, minus VBUS"), so the Launchpad needs 5 V injected -- by a PASSIVE
 * injector: libDaisy's host has no hub class, and a powered "OTG adapter"
 * with a hub inside enumerates as the hub (seen 2026-09-25: VIA 2109:2817).
 * libDaisy runs one USB role per boot on that port: while this driver owns
 * it there is no HostLink and no DFU-over-USB.
 *
 * MK3 Programmer mode (Launchpad Mini MK3 programmer's reference): entered
 * with SysEx F0 00 20 29 02 0D 0E 01 F7. Grid pad = note 10*row + col,
 * row 1 at the BOTTOM, col 1 at the left; the right-hand column is CC
 * 19, 29 .. 89; the top row is CC 91..98; the logo is 99. Presses are
 * velocity/value 127, releases 0. LED colour = palette index (0..127) as
 * the velocity/value on channel 1 (static).
 *
 * The MK3 has two USB-MIDI cables (DAW and MIDI). Which is which is not
 * assumed: the mode switch and the LEDs go to both, and incoming events are
 * taken from whichever cable delivers the first one.
 *
 * Call Init() once, Poll() every millisecond from the control loop (never
 * from the audio callback). Poll runs the USB host, turns incoming packets
 * into events, and sends only the LEDs that changed, at most one 64-byte
 * USB transfer per call and never waiting for the bus.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace lp
{

/* Colours: MK3 palette indices. */
constexpr uint8_t kOff       = 0;
constexpr uint8_t kWhite     = 3;
constexpr uint8_t kRed       = 5;
constexpr uint8_t kRedDim    = 7;
constexpr uint8_t kOrange    = 9;
constexpr uint8_t kAmber     = 13;   /* yellow in the palette */
constexpr uint8_t kAmberDim  = 15;
constexpr uint8_t kYellow    = 13;
constexpr uint8_t kGreen     = 21;
constexpr uint8_t kGreenDim  = 23;
constexpr uint8_t kCyan      = 37;
constexpr uint8_t kBlue      = 45;
constexpr uint8_t kMagenta   = 53;
constexpr uint8_t kGrey      = 1;
constexpr uint8_t kOrangeDim = 11;
constexpr uint8_t kCyanDim   = 39;
constexpr uint8_t kBlueDim   = 47;
constexpr uint8_t kMagentaDim = 55;

enum class Kind : uint8_t { Grid, Side, Top };

struct Event
{
    Kind    kind;
    uint8_t x;    /* grid 0..7 (left to right), top 0..7 */
    uint8_t y;    /* grid 0..7 (top to bottom), side 0..7 */
    bool    down;
};

void Init();
void Poll(uint32_t now_ms);
bool Connected();
bool PopEvent(Event* e);

/* The LED framebuffer. Changes go out on the next Polls. */
void SetGrid(uint8_t x, uint8_t y, uint8_t col);
void SetSide(uint8_t y, uint8_t col);
void SetTop(uint8_t x, uint8_t col);
void SetLogo(uint8_t col);
void ClearAll();

/* Where the USB host is, for a status light:
 *   0 no device on the wire (no D+ pull-up seen)
 *   1 a device is attached, enumeration in progress or stuck
 *   2 the host gave up (abort / unsupported), or an error fired
 *   3 a MIDI device is active */
uint8_t Stage();

/* Enumeration forensics, latched at the first abort. */
struct Diag
{
    uint8_t  state_before_abort; /* HOST_StateTypeDef reached last, 0..13 */
    uint8_t  enum_at_abort;      /* ENUM_StateTypeDef + 1, 0 = no abort yet */
    bool     vid_ok;             /* the device descriptor said Novation */
    uint16_t aborts;
};
Diag Diagnostics();

/* A text report of the host's state changes and what it read from the
 * device, for writing to the SD card. Returns the length written. */
int Report(char* buf, int cap);

/* Diagnostics for a readout: packets received, transfers sent. */
uint32_t RxCount();
uint32_t TxCount();

} // namespace lp

/* ---------------------------------------------------------------------------
 * Novation Launch Control XL (0x1235:0x0061), alongside the Mini through the
 * same hub. The driver selects factory template 1 at connect (and again if
 * the template is changed on the device); the MIDI channel is ignored.
 * Knobs: 3 rows x 8 (CC 13-20, 29-36, 49-56), faders: 8 (CC 77-84),
 * buttons: 2 rows x 8 under the faders (notes 41-44 57-60 / 73-76 89-92).
 * Knob and fader values are kept as a table -- read them with Knob()/Fader(),
 * which say whether the value changed since the last read -- so a fast
 * sweep never overflows a queue. Button presses are queued.
 */
namespace xl
{

/* LED colour: red 0..3, green 0..3 (bicolour). */
constexpr uint8_t Col(uint8_t red, uint8_t green)
{
    return (uint8_t)(((green & 3u) << 4) | (red & 3u) | 0x0Cu);
}
constexpr uint8_t kOff      = Col(0, 0);
constexpr uint8_t kRed      = Col(3, 0);
constexpr uint8_t kRedDim   = Col(1, 0);
constexpr uint8_t kGreen    = Col(0, 3);
constexpr uint8_t kGreenDim = Col(0, 1);
constexpr uint8_t kAmber    = Col(3, 3);
constexpr uint8_t kAmberDim = Col(1, 1);

struct Button
{
    uint8_t row; /* 0 = upper row, 1 = lower row */
    uint8_t col; /* 0..7 */
    bool    down;
};

bool Connected();
/* True if the control moved since the last call; *v is its value 0..127. */
bool Knob(uint8_t row, uint8_t col, uint8_t* v);
bool Fader(uint8_t col, uint8_t* v);
/* The last value seen, whether or not it changed. */
uint8_t KnobValue(uint8_t row, uint8_t col);
uint8_t FaderValue(uint8_t col);
bool PopButton(Button* b);

void SetKnobLed(uint8_t row, uint8_t col, uint8_t colour);
void SetButtonLed(uint8_t row, uint8_t col, uint8_t colour);

} // namespace xl

/* ---------------------------------------------------------------------------
 * An XInput gamepad (e.g. a Haute42 leverless on GP2040-CE in XInput mode,
 * 045E:028E) through the same hub. Only through the hub: plugged straight
 * into the Lab it is not recognised. What is held is kept as a bit mask --
 * the buttons are for holding, and a mask cannot overflow a queue.
 * Bits 0-15 are XInput's wButtons; the triggers count as buttons 16/17.
 */
namespace pad
{

constexpr uint32_t kUp    = 1u << 0;
constexpr uint32_t kDown  = 1u << 1;
constexpr uint32_t kLeft  = 1u << 2;
constexpr uint32_t kRight = 1u << 3;
constexpr uint32_t kStart = 1u << 4;
constexpr uint32_t kBack  = 1u << 5;
constexpr uint32_t kL3    = 1u << 6;
constexpr uint32_t kR3    = 1u << 7;
constexpr uint32_t kLB    = 1u << 8;
constexpr uint32_t kRB    = 1u << 9;
constexpr uint32_t kGuide = 1u << 10;
constexpr uint32_t kA     = 1u << 12;
constexpr uint32_t kB     = 1u << 13;
constexpr uint32_t kX     = 1u << 14;
constexpr uint32_t kY     = 1u << 15;
constexpr uint32_t kLT    = 1u << 16;
constexpr uint32_t kRT    = 1u << 17;

bool     Connected();
uint32_t Buttons();      /* held now */
uint32_t ReportCount();  /* reports received, for a readout */

} // namespace pad

/* ---------------------------------------------------------------------------
 * Any other class-compliant USB-MIDI device -- a keyboard, any vendor --
 * plugged straight in (through a passive 5 V injector) or through the hub.
 * Its notes and sustain pedal arrive as channel-1 messages, every cable and
 * channel merged: 90 n v, 80 n 00, B0 40 7F/00. Nothing is sent to it.
 * When it goes away every note it held is let go, and the pedal: plugged
 * straight in, at the host's disconnect; behind the hub, when the port
 * check sees it gone -- within 100 ms x the hub's watched ports (up to
 * 400 ms with four), during which it may still sound. Likewise a
 * Launchpad's held pads, a Launch Control's held buttons and a gamepad's
 * buttons are released when it is unplugged. The plain MIDI host (no hub) only serves a device
 * whose FIRST interface is Audio class with the MIDIStreaming interface
 * among the first two (/lpdiag.txt says "plain MIDI host can serve it");
 * anything else needs the hub.
 *
 * In Phone and Phone+Audio modes (ctrl:: below) the keyboard is the phone's
 * instead: notes and sustain it forwards with CTRL (types 6 and 7) arrive
 * here the same way, held notes tracked and let go just the same.
 */
namespace keys
{

bool     Connected();
bool     Held();                /* a key is down */
bool     PopMsg(uint8_t msg[3]);
uint32_t MsgCount();            /* messages queued since boot */
uint32_t DropCount();           /* messages lost to a full queue */

/* Phone modes: USB-MIDI event packets that the host of the Lab's device
 * port sent beside HostLink (a keyboard hosting the Lab: PROTECTOR's CLOCK
 * OUT = LAB). They take a USB keyboard's path (umk_keys_rx_ctl: Keys ch,
 * CC 86/87, Stop and CC 123 let go). Main loop only. */
void DevicePackets(const uint8_t* buf, size_t len);

} // namespace keys

/* ---------------------------------------------------------------------------
 * The remote backend (HostLink 0x77 CTRL, CONTROLLERS.md). In Phone and
 * Phone+Audio modes the Lab is a USB device, so the iPad or iPhone hosts the
 * controllers on its hub and forwards their events. With the remote backend
 * enabled, lp::, xl::, pad:: and keys:: answer from what the phone sends
 * instead of the USB host: Connected() follows the present bits, events land
 * in the same queues and tables, and the LED setters fill the same framebuffers,
 * which CTRL's reply returns for the phone to show. lp::Poll() (the USB
 * host) is never called then.
 *
 * Hardware-free (launchpad_core.cpp). Call everything from the control loop.
 */
namespace ctrl
{

constexpr uint8_t  kLaunchpad = 1u << 0; /* present bits */
constexpr uint8_t  kControlXl = 1u << 1;
constexpr uint8_t  kGamepad   = 1u << 2;
constexpr uint8_t  kKeyboard  = 1u << 3; /* notes and sustain (keys::) */
constexpr uint8_t  kAll       = kLaunchpad | kControlXl | kGamepad | kKeyboard;
constexpr uint32_t kTimeoutMs = 1000u;   /* no request this long: all unplugged */
constexpr int      kLpLeds    = 81;
constexpr int      kXlLeds    = 40;

/* Event types (4 bytes each: type, a, b, c). */
enum : uint8_t { kEvPad = 1, kEvKnob = 2, kEvFader = 3, kEvButton = 4, kEvGamepad = 5,
                 kEvNote = 6, kEvSustain = 7 };

/* Use the remote backend instead of the USB host (once, at boot). Turning
 * it off unplugs every remote controller. */
void Enable(bool on);
bool Enabled();

/* One CTRL request: the present bits, then n events of 4 bytes. A
 * controller whose bit goes clear is unplugged at once: its held pads and
 * buttons are released (as events), the gamepad mask clears, and the
 * keyboard's held notes and sustain pedal are let go (keys::). Events for
 * a controller that is not present, and malformed or unknown events, are
 * skipped. Returns how many events were applied. Ignored while disabled. */
int Apply(uint8_t present, const uint8_t* events, uint8_t n, uint32_t now_ms);

/* The timeout: with no request for kTimeoutMs, every controller unplugs. */
void Tick(uint32_t now_ms);

uint8_t        Present();
const uint8_t* LpLeds();   /* kLpLeds, CTRL's layout */
const uint8_t* XlLeds();   /* kXlLeds, CTRL's layout */

} // namespace ctrl
