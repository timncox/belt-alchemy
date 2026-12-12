/**
 * @file midi_usb_transport.cpp
 * @brief HostLink over USB MIDI (target-only).  See midi_usb_transport.h.
 */

#include "midi_usb_transport.h"

#include "usbd_def.h"     /* USBD_DescriptorsTypeDef               */
#include "usbd_desc.h"    /* FS_Desc / HS_Desc descriptor tables   */
#include "usbd_ctlreq.h"  /* USBD_GetString                        */
#include "usb_audio.h"    /* Phone+Audio: UAC_MidiSetRx / Transmit */

/* libDaisy's descriptor switch (src/hid/usb.cpp); daisy::MidiUsbTransport
 * sets it the same way before UsbHandle::Init. */
extern "C" uint8_t usbd_mode;
/* USBD_MODE_MIDI in libDaisy's patched usbd_cdc.h, which is not on an app's
 * include path. */
constexpr uint8_t kUsbdModeMidi = 1u;

namespace alchemy {
namespace hostlink {

namespace {

/* Same product-string override as cdc_transport.cpp: the ST core reads the
 * product string through a function pointer, so repointing it before
 * USBD_Init renames the device without touching libDaisy. */
const char* s_product_name = nullptr;
uint8_t     s_product_desc[2u + 2u * 48u];

uint8_t* ProductStrOverride(USBD_SpeedTypeDef /*speed*/, uint16_t* length)
{
    USBD_GetString(reinterpret_cast<uint8_t*>(const_cast<char*>(s_product_name)),
                   s_product_desc, length);
    return s_product_desc;
}

} // namespace

MidiUsbHostTransport* MidiUsbHostTransport::s_instance = nullptr;

void MidiUsbHostTransport::Init(daisy::UsbHandle& usb,
                                daisy::UsbHandle::UsbPeriph periph,
                                const char* product_name)
{
    usb_       = &usb;
    periph_    = periph;
    s_instance = this;

    if (product_name != nullptr)
    {
        s_product_name = product_name;
        USBD_DescriptorsTypeDef& desc =
            (periph == daisy::UsbHandle::FS_INTERNAL) ? FS_Desc : HS_Desc;
        desc.GetProductStrDescriptor = &ProductStrOverride;
    }

    usbd_mode = kUsbdModeMidi;
    usb.Init(periph);
    usb.SetReceiveCallback(&MidiUsbHostTransport::RxTrampoline, periph);
}

void MidiUsbHostTransport::InitOnAudio()
{
    usb_       = nullptr;
    on_audio_  = true;
    s_instance = this;
    UAC_MidiSetRx(&MidiUsbHostTransport::RxTrampolineAudio);
}

void MidiUsbHostTransport::RxTrampoline(uint8_t* buf, uint32_t* len)
{
    if (s_instance && buf && len) s_instance->OnRx(buf, *len);
}

void MidiUsbHostTransport::RxTrampolineAudio(const uint8_t* buf, uint32_t len)
{
    if (s_instance && buf) s_instance->OnRx(buf, len);
}

bool MidiUsbHostTransport::Transmit(uint8_t* buf, size_t n)
{
    if (on_audio_) return UAC_MidiTransmit(buf, static_cast<uint16_t>(n)) != 0u;
    return ((periph_ == daisy::UsbHandle::FS_INTERNAL) ? usb_->TransmitInternal(buf, n)
                                                       : usb_->TransmitExternal(buf, n))
           == daisy::UsbHandle::Result::OK;
}

void MidiUsbHostTransport::OnRx(const uint8_t* buf, uint32_t len)
{
    /* IRQ context, single producer.  On overflow, count and drop. */
    /* Channel messages beside HostLink (a keyboard hosting the Lab):
     * note off/on, control change, Stop. Whole packets, for keys:: */
    rx_xfers_++;
    rx_bytes_ += len;
    for (uint32_t i = 0u; i + 4u <= len; i += 4u)
    {
        const uint32_t pk = (uint32_t)buf[i] << 24 | (uint32_t)buf[i + 1u] << 16
                          | (uint32_t)buf[i + 2u] << 8 | buf[i + 3u];
        if (rx_pkts_ < 16u) first_[rx_pkts_] = pk;
        last_[rx_pkts_ & 15u] = pk;
        rx_pkts_++;
    }
    /* Picked by the status byte, not the code index (a host may set the
     * CIN or cable bits its own way): note off/on, control change, Stop.
     * Stored with a standard CIN, cable 0. */
    for (uint32_t i = 0u; i + 4u <= len; i += 4u)
    {
        const uint8_t st = buf[i + 1u];
        uint8_t       cin;
        if (st >= 0x80u && st < 0xC0u && (st & 0xF0u) != 0xA0u) cin = static_cast<uint8_t>(st >> 4);
        else if (st == 0xFCu) cin = 0xFu;
        else continue;
        voice_seen_++;
        const uint16_t next = static_cast<uint16_t>((voice_w_ + 4u) & (kVoiceRing - 1u));
        if (next == voice_r_) { rx_dropped_++; continue; }
        voice_[voice_w_]      = cin;
        voice_[voice_w_ + 1u] = st;
        voice_[voice_w_ + 2u] = cin == 0xFu ? 0u : static_cast<uint8_t>(buf[i + 2u] & 0x7Fu);
        voice_[voice_w_ + 3u] = cin == 0xFu ? 0u : static_cast<uint8_t>(buf[i + 3u] & 0x7Fu);
        voice_w_ = next;
    }
    decoder_.FeedUsb(buf, len, [this](uint8_t b) {
        const uint16_t next = static_cast<uint16_t>((rx_w_ + 1u) & (kRxRing - 1u));
        if (next == rx_r_)
        {
            rx_dropped_++;
            return;
        }
        rx_[rx_w_] = b;
        rx_w_      = next;
    });
}

size_t MidiUsbHostTransport::Read(uint8_t* dst, size_t max)
{
    size_t         n = 0u;
    const uint16_t w = rx_w_;
    while (rx_r_ != w && n < max)
    {
        dst[n++] = rx_[rx_r_];
        rx_r_    = static_cast<uint16_t>((rx_r_ + 1u) & (kRxRing - 1u));
    }
    return n;
}

size_t MidiUsbHostTransport::ReadVoice(uint8_t* dst, size_t max)
{
    size_t         n = 0u;
    const uint16_t w = voice_w_;
    while (voice_r_ != w && n + 4u <= max)
    {
        for (uint32_t k = 0u; k < 4u; k++) dst[n++] = voice_[voice_r_ + k];
        voice_r_ = static_cast<uint16_t>((voice_r_ + 4u) & (kVoiceRing - 1u));
    }
    return n;
}

int MidiUsbHostTransport::FirstPackets(uint32_t* out, int cap) const
{
    int n = (int)(rx_pkts_ < 16u ? rx_pkts_ : 16u);
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) out[i] = first_[i];
    return n;
}

int MidiUsbHostTransport::LastPackets(uint32_t* out, int cap) const
{
    const uint32_t total = rx_pkts_;
    int n = (int)(total < 16u ? total : 16u);
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) out[i] = last_[(total - (uint32_t)n + (uint32_t)i) & 15u];
    return n;
}

size_t MidiUsbHostTransport::WriteSpace() const
{
    const uint16_t used = static_cast<uint16_t>((tx_w_ - tx_r_) & (kTxRing - 1u));
    return kTxRing - 1u - used;
}

size_t MidiUsbHostTransport::Write(const uint8_t* src, size_t n)
{
    size_t accepted = 0u;
    while (accepted < n)
    {
        const uint16_t next = static_cast<uint16_t>((tx_w_ + 1u) & (kTxRing - 1u));
        if (next == tx_r_) break;
        tx_[tx_w_] = src[accepted++];
        tx_w_      = next;
    }
    return accepted;
}

void MidiUsbHostTransport::Pump()
{
    if (!usb_ && !on_audio_) return;

    /* A prepared chunk the endpoint refused last time goes first: the
     * other buffer may still be in flight until this one is accepted. */
    if (pending_len_ > 0u)
    {
        if (!Transmit(chunk_[chunk_sel_], pending_len_)) return;
        chunk_sel_ ^= 1u;
        pending_len_ = 0u;
    }

    if (tx_w_ == tx_r_) return;

    /* Up to one SysEx message's worth of the stream, wrapped. */
    uint8_t raw[hlmidi::kMaxRawPerMessage];
    size_t  n = 0u;
    while (tx_r_ != tx_w_ && n < sizeof raw)
    {
        raw[n++] = tx_[tx_r_];
        tx_r_    = static_cast<uint16_t>((tx_r_ + 1u) & (kTxRing - 1u));
    }
    pending_len_ = static_cast<uint16_t>(hlmidi::EncodeUsb(raw, n, chunk_[chunk_sel_], kChunk));

    if (pending_len_ > 0u && Transmit(chunk_[chunk_sel_], pending_len_))
    {
        chunk_sel_ ^= 1u;
        pending_len_ = 0u;
    }
}

} // namespace hostlink
} // namespace alchemy
