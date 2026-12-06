/* xHCI host driver: PCI discovery, USB hubs (boot enumeration) and HID devices.
 * DMA buffers use the kernel's identity-mapped low 4 GiB. */
#include "xhci.h"
#include "usb_hid.h"
#include "mouse.h"
#include "io.h"
#include "malloc.h"
#include "string.h"
#include "print.h"
#include "paging.h"

#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC
#define XHCI_MAX_SLOTS 32
#define XHCI_MAX_PORTS 32
#define XHCI_MAX_HUB_DEPTH 5
#define XHCI_RING_SIZE 64
#define XHCI_EVENT_SIZE 256
#define XHCI_CTX_MAX 64
#define XHCI_RING_ALIGNMENT 65536
#define XHCI_EP0_RING_SIZE 16
#define XHCI_EP0_TIMEOUT_MS 800
#define PORTSC_CHANGE_BITS (0x7Fu << 17)
#define XHCI_MAX_CONTROLLERS 8

typedef struct { uint32_t p0, p1, status, control; } xhci_trb_t;
typedef struct { uint64_t address; uint32_t size, reserved; } xhci_erst_t;
typedef struct {
    uint8_t slot, port, dci, report_size, protocol;
    uint8_t subclass;
    uint8_t parent_hub_slot, parent_port, hub_depth;
    uint8_t tt_hub_slot, tt_port;
    uint8_t hub_ports, hub_protocol, hub_ttt, is_hub;
    uint32_t route_string;
    uint16_t packet_size;
    uint8_t address, speed, interface_number, endpoint_address;
    uint8_t configured;
    uint16_t vendor, product;
    // Puntatore assoluto (tablet): 1 se il descriptor descrive X/Y
    // assoluti; sotto i campi in bit nel report + min/max logici.
    uint8_t abs_mouse;
    uint16_t ax_off, ay_off, btn_off;
    uint8_t ax_bits, ay_bits, btn_bits;
    int32_t ax_min, ax_max, ay_min, ay_max;
    uint8_t *ep0_ring;
    uint8_t *hid_ring;
    uint8_t *report;
    uint16_t hid_prod;
    uint16_t ep0_prod;
    uint8_t hid_cycle, ep0_cycle;
    uint8_t queued, hid_error, hid_fail;
} xhci_device_t;

static volatile uint8_t *mmio;
static volatile uint8_t *op;
static volatile uint8_t *runtime;
static volatile uint8_t *doorbells;
static uint32_t caplen, max_slots, max_ports, context_size;
static bool ready;
static bool port_power_control;
static unsigned int connected_port_count;
static unsigned int failed_port_count;
static unsigned int hub_device_count;
static uint32_t root_connected_bitmap;
static uint32_t root_powered_bitmap;
static uint32_t root_attempted_bitmap;
static uint32_t usb3_port_bitmap;
static uint8_t last_failed_port;
static const char *last_failed_stage = "nessuna";
static const char *enum_stage = "inizializzazione";
static unsigned int hid_protocol_fallback_count;
static uint8_t last_transfer_completion;
static uint8_t last_transfer_event_type;
static uint8_t last_transfer_event_slot;
static uint32_t last_transfer_residual;
static bool last_transfer_event_seen;
static uint8_t last_protocol_completion;
static uint8_t active_pci_bus, active_pci_device, active_pci_function;
static bool last_command_failed, last_command_event_seen;
static uint8_t last_command_type, last_command_completion, last_command_slot;
static const char *last_command_stage = "nessuno";

typedef struct {
    uint32_t portsc, ep0_residual;
    uint8_t attempts, speed, failed, ep0_seen, ep0_type, ep0_slot, ep0_completion;
    uint8_t command_failed, command_seen, command_type, command_completion;
    uint8_t command_slot;
    const char *stage, *command_stage;
} xhci_port_diag_t;
static xhci_port_diag_t root_port_diag[XHCI_MAX_PORTS];

typedef struct {
    uint8_t bus, device, function, started;
    const char *stage;
} xhci_candidate_diag_t;
static xhci_candidate_diag_t candidate_diag[XHCI_MAX_CONTROLLERS];
static unsigned int candidate_diag_count;

static bool get_descriptor(xhci_device_t *dev, uint8_t type, uint8_t index,
                           uint16_t lang, uint8_t *buf, uint16_t len);
static bool control_transfer(xhci_device_t *dev, uint8_t request_type,
                             uint8_t request, uint16_t value, uint16_t index,
                             uint8_t *data, uint16_t length);
static void xhci_print_num(unsigned int value);
static void xhci_delay_ms(uint32_t ms);
static bool xhci_power_root_ports(volatile uint8_t *op_regs,
                                  uint32_t ports, bool power_control);
static uint8_t hid_abs_fail;
static uint64_t xhci_tsc_hz(void);
static uint64_t xhci_rdtsc(void);
static void hid_handle_transfer_event(const xhci_trb_t *ev);
static void queue_interrupt(xhci_device_t *dev);

// Campi diagnostici dell'ultimo assoluto fallito (via hid_dbg).
static uint16_t hid_dbg_replen;
static uint8_t hid_dbg_epsz, hid_dbg_fail;
static uint32_t hid_dbg_comp;

static int32_t hid_sext(uint32_t v, uint8_t sz)
{
    // Sign-extend di un valore su sz byte (minimi logici negativi).
    if (sz == 1 && (v & 0x80u)) return (int32_t)(v | 0xFFFFFF00u);
    if (sz == 2 && (v & 0x8000u)) return (int32_t)(v | 0xFFFF0000u);
    return (int32_t)v;
}

// Cerca X/Y ASSOLUTI nel report descriptor (tablet/touchscreen). Riempie
// i campi abs_* di dev. Ritorna false se non e' un puntatore assoluto
// (mouse relativi non-boot restano non supportati, come prima).
static bool hid_parse_absolute(const uint8_t *d, size_t len,
                               xhci_device_t *dev)
{
    uint32_t page = 0;
    int32_t lmin = 0, lmax = 0;
    uint32_t rsize = 0, rcount = 0;
    uint32_t pend_u[16];
    uint32_t pend_p[16];
    int pend_n = 0;
    uint32_t pos = 0;
    int has_id = 0;
    bool have_x = false, have_y = false, have_btn = false;
    uint16_t xo = 0, yo = 0, bo = 0;
    uint8_t xb = 0, yb = 0, bb = 0;
    int32_t xn = 0, xx = 0, yn = 0, yx = 0;
    size_t i = 0;
    while (i < len)
    {
        uint8_t pre = d[i++];
        uint8_t sz = pre & 3u;
        uint8_t typ = (pre >> 2) & 3u;
        uint8_t tag = (pre >> 4) & 15u;
        if (sz == 3 || i + sz > len) return false;
        uint32_t val = 0;
        for (uint8_t k = 0; k < sz; k++)
            val |= (uint32_t)d[i + k] << (8u * k);
        i += sz;
        if (typ == 1)
        {
            if (tag == 0) page = val;
            else if (tag == 1) lmin = hid_sext(val, sz ? sz : 1);
            else if (tag == 2) lmax = hid_sext(val, sz ? sz : 1);
            else if (tag == 4) has_id = 1;
            else if (tag == 7) rsize = val;
            else if (tag == 9) rcount = val;
        }
        else if (typ == 2)
        {
            if ((tag == 0 || tag == 1) && pend_n < 16)
            {
                pend_u[pend_n] = val;
                pend_p[pend_n] = page;
                pend_n++;
            }
        }
        else if (typ == 0)
        {
            if (tag == 8)
            {
                uint32_t is_var = (val >> 1) & 1u;
                uint32_t is_rel = (val >> 2) & 1u;
                if (is_var && rsize && rcount &&
                    (rsize == 8 || rsize == 16 || rsize == 32))
                {
                    for (uint32_t f = 0; f < rcount; f++)
                    {
                        uint32_t u = 0, pg = 0;
                        if (f < (uint32_t)pend_n)
                        {
                            u = pend_u[f];
                            pg = pend_p[f];
                        }
                        else if (pend_n == 1)
                        {
                            u = pend_u[0];
                            pg = pend_p[0];
                        }
                        else
                            continue;
                        uint16_t off = (uint16_t)(pos + f * rsize);
                        bool is_x = (pg == 1 && u == 0x30) ||
                                    (pg == 0x0D && u == 0x30);
                        bool is_y = (pg == 1 && u == 0x31) ||
                                    (pg == 0x0D && u == 0x31);
                        bool is_btn = (pg == 9 && u >= 1 && u <= 8) ||
                                      (pg == 0x0D && u == 0x42);
                        if (is_x && !have_x && !is_rel)
                        {
                            xo = off; xb = (uint8_t)rsize;
                            xn = lmin; xx = lmax; have_x = true;
                        }
                        else if (is_y && !have_y && !is_rel)
                        {
                            yo = off; yb = (uint8_t)rsize;
                            yn = lmin; yx = lmax; have_y = true;
                        }
                        else if (is_btn && !have_btn)
                        {
                            bo = off;
                            uint32_t nbb = rcount * rsize;
                            bb = (uint8_t)(nbb > 8 ? 8 : nbb);
                            if (!bb) bb = 1;
                            have_btn = true;
                        }
                    }
                    pos += rsize * rcount;
                }
                else if (rsize && rcount)
                {
                    pos += rsize * rcount;
                }
                pend_n = 0;
            }
            else
            {
                pend_n = 0;
            }
        }
    }
    if (!have_x || !have_y || xx <= xn || yx <= yn)
        return false; // non e' un assoluto usabile
    if (pos > 2048)
        return false; // report assurdo: non fidarsi
    if (has_id)
    {
        xo += 8; yo += 8;
        if (have_btn) bo += 8;
    }
    dev->abs_mouse = 1;
    dev->ax_off = xo; dev->ax_bits = xb;
    dev->ax_min = xn; dev->ax_max = xx;
    dev->ay_off = yo; dev->ay_bits = yb;
    dev->ay_min = yn; dev->ay_max = yx;
    dev->btn_off = bo; dev->btn_bits = have_btn ? bb : 0;
    return true;
}

// Prova ad agganciare un puntatore non-boot come tablet assoluto:
// scarica il report descriptor e cerca X/Y assoluti. Ritorna false se
// non e' un assoluto (resta non supportato, come prima).
// Layout assunto per tablet QEMU/VirtualBox (il fetch del descriptor va
// sempre in timeout in emulazione): byte0 = buttons, X 16-bit assoluto
// a bit8, Y 16-bit assoluto a bit24, range logico 0..0x7fff, niente
// report ID.
static uint8_t hid_abs_assumed;
static void hid_attach_assumed(xhci_device_t *dev)
{
    if (!dev) return;
    dev->abs_mouse = 1;
    dev->ax_off = 8; dev->ax_bits = 16; dev->ax_min = 0; dev->ax_max = 0x7fff;
    dev->ay_off = 24; dev->ay_bits = 16; dev->ay_min = 0; dev->ay_max = 0x7fff;
    dev->btn_off = 0; dev->btn_bits = 8;
    hid_abs_assumed = 1;
}

static bool hid_attach_absolute(xhci_device_t *dev, uint16_t rep_len)
{
    if (!dev) return false;
    hid_dbg_fail = 0;
    hid_abs_assumed = 0;
    uint16_t want = rep_len && rep_len <= 512 ? rep_len : 256;
    static uint8_t desc[512];
    hid_dbg_replen = rep_len;
    hid_dbg_epsz = dev->packet_size;
    // 1 tentativo con 0x81 (class request). Se fallisce: layout ASSUNTO.
    if (!control_transfer(dev, 0x81, 6, (uint16_t)(0x22u << 8),
                          dev->interface_number, desc, want))
    {
        hid_dbg_fail = 1;
        hid_dbg_comp = last_transfer_completion;
        // Fallback layout assunto (QEMU tablet / VirtualBox tablet):
        // byte0=buttons, X 16-bit abs 0..0x7fff a bit8, Y a bit24.
        hid_attach_assumed(dev);
        return dev->abs_mouse == 1;
    }
    bool ok = hid_parse_absolute(desc, want, dev);
    hid_abs_fail = ok ? 0 : 2;
    if (!ok) hid_dbg_fail |= 64u;
    return ok;
}
static unsigned int hid_report_count;
static unsigned int hid_short_packet_count;
static unsigned int hid_transfer_event_count;
static unsigned int hid_transfer_error_count;
static uint8_t last_hid_completion;

static uint32_t command_index;
static uint8_t command_cycle = 1;
static uint32_t event_index;
static uint8_t event_cycle = 1;
static xhci_device_t devices[XHCI_MAX_SLOTS];
static unsigned int device_count;

// Diagnostica enum HID: cosa si e' visto e come e' finita.
// outcome: 0=tastiera, 1=mouse relativo, 2=tablet assoluto,
// 3=rifiutato, 4=niente interfaccia/ep, 5=desc non letto, 6=non assoluto,
// 7=assoluto con layout assunto (descriptor non leggibile).
#define HID_SEEN_MAX 8
typedef struct {
    uint16_t vid, pid;
    uint8_t subclass, proto;
    uint16_t replen;
    uint8_t outcome;
} hid_seen_t;
static hid_seen_t hid_seen[HID_SEEN_MAX];
static unsigned int hid_seen_n;

typedef struct {
    volatile uint8_t *mmio, *op, *runtime, *doorbells;
    uint32_t caplen, max_slots, max_ports, context_size;
    bool ready, port_power_control;
    unsigned int connected_port_count, failed_port_count, hub_device_count;
    uint32_t root_connected_bitmap, root_powered_bitmap;
    uint32_t root_attempted_bitmap;
    uint32_t usb3_port_bitmap;
    uint8_t last_failed_port;
    const char *last_failed_stage, *enum_stage;
    unsigned int hid_protocol_fallback_count;
    uint8_t last_transfer_completion, last_transfer_event_type;
    uint8_t last_transfer_event_slot;
    uint32_t last_transfer_residual;
    bool last_transfer_event_seen;
    uint8_t last_protocol_completion;
    bool last_command_failed, last_command_event_seen;
    uint8_t last_command_type, last_command_completion, last_command_slot;
    const char *last_command_stage;
    uint8_t active_pci_bus, active_pci_device, active_pci_function;
    uint16_t hid_dbg_replen;
    uint8_t hid_dbg_epsz, hid_dbg_fail;
    uint32_t hid_dbg_comp;
    unsigned int hid_report_count, hid_short_packet_count;
    unsigned int hid_transfer_event_count, hid_transfer_error_count;
    uint8_t last_hid_completion;
    uint32_t command_index, event_index;
    uint8_t command_cycle, event_cycle;
    xhci_device_t devices[XHCI_MAX_SLOTS];
    unsigned int device_count;
    hid_seen_t hid_seen[HID_SEEN_MAX];
    unsigned int hid_seen_n;
    xhci_trb_t *cmd_ring, *event_ring;
    xhci_erst_t *erst;
    uint64_t *dcbaa;
    uint8_t *input_context[XHCI_MAX_SLOTS];
    uint8_t *output_context[XHCI_MAX_SLOTS];
    uint64_t *scratchpads;
    uint32_t scratchpad_count;
    xhci_port_diag_t root_port_diag[XHCI_MAX_PORTS];
} xhci_state_t;

static xhci_state_t xhci_states[XHCI_MAX_CONTROLLERS];
static unsigned int xhci_state_count;
// Dichiarazioni anticipate: le strutture DMA sono definite più sotto.
static xhci_trb_t *cmd_ring;
static xhci_trb_t *event_ring;
static xhci_erst_t *erst;
static uint64_t *dcbaa;
static uint8_t *input_context[XHCI_MAX_SLOTS];
static uint8_t *output_context[XHCI_MAX_SLOTS];
static uint64_t *scratchpads;
static uint32_t scratchpad_count;

static void xhci_state_save(xhci_state_t *s)
{
    s->mmio=mmio; s->op=op; s->runtime=runtime; s->doorbells=doorbells;
    s->caplen=caplen; s->max_slots=max_slots; s->max_ports=max_ports;
    s->context_size=context_size; s->ready=ready;
    s->port_power_control=port_power_control;
    s->connected_port_count=connected_port_count;
    s->failed_port_count=failed_port_count; s->hub_device_count=hub_device_count;
    s->root_connected_bitmap=root_connected_bitmap;
    s->root_powered_bitmap=root_powered_bitmap;
    s->root_attempted_bitmap=root_attempted_bitmap;
    s->usb3_port_bitmap=usb3_port_bitmap;
    s->last_failed_port=last_failed_port; s->last_failed_stage=last_failed_stage;
    s->enum_stage=enum_stage;
    s->hid_protocol_fallback_count=hid_protocol_fallback_count;
    s->last_transfer_completion=last_transfer_completion;
    s->last_transfer_event_type=last_transfer_event_type;
    s->last_transfer_event_slot=last_transfer_event_slot;
    s->last_transfer_residual=last_transfer_residual;
    s->last_transfer_event_seen=last_transfer_event_seen;
    s->last_protocol_completion=last_protocol_completion;
    s->last_command_failed=last_command_failed;
    s->last_command_event_seen=last_command_event_seen;
    s->last_command_type=last_command_type;
    s->last_command_completion=last_command_completion;
    s->last_command_slot=last_command_slot;
    s->last_command_stage=last_command_stage;
    s->active_pci_bus=active_pci_bus; s->active_pci_device=active_pci_device;
    s->active_pci_function=active_pci_function;
    s->hid_dbg_replen=hid_dbg_replen; s->hid_dbg_epsz=hid_dbg_epsz;
    s->hid_dbg_fail=hid_dbg_fail; s->hid_dbg_comp=hid_dbg_comp;
    s->hid_report_count=hid_report_count;
    s->hid_short_packet_count=hid_short_packet_count;
    s->hid_transfer_event_count=hid_transfer_event_count;
    s->hid_transfer_error_count=hid_transfer_error_count;
    s->last_hid_completion=last_hid_completion;
    s->command_index=command_index; s->command_cycle=command_cycle;
    s->event_index=event_index; s->event_cycle=event_cycle;
    memcpy(s->devices, devices, sizeof(devices)); s->device_count=device_count;
    memcpy(s->hid_seen, hid_seen, sizeof(hid_seen)); s->hid_seen_n=hid_seen_n;
    s->cmd_ring=cmd_ring; s->event_ring=event_ring; s->erst=erst;
    s->dcbaa=dcbaa;
    memcpy(s->input_context,input_context,sizeof(input_context));
    memcpy(s->output_context,output_context,sizeof(output_context));
    s->scratchpads=scratchpads; s->scratchpad_count=scratchpad_count;
    memcpy(s->root_port_diag,root_port_diag,sizeof(root_port_diag));
}

static void xhci_state_load(const xhci_state_t *s)
{
    mmio=s->mmio; op=s->op; runtime=s->runtime; doorbells=s->doorbells;
    caplen=s->caplen; max_slots=s->max_slots; max_ports=s->max_ports;
    context_size=s->context_size; ready=s->ready;
    port_power_control=s->port_power_control;
    connected_port_count=s->connected_port_count;
    failed_port_count=s->failed_port_count; hub_device_count=s->hub_device_count;
    root_connected_bitmap=s->root_connected_bitmap;
    root_powered_bitmap=s->root_powered_bitmap;
    root_attempted_bitmap=s->root_attempted_bitmap;
    usb3_port_bitmap=s->usb3_port_bitmap;
    last_failed_port=s->last_failed_port; last_failed_stage=s->last_failed_stage;
    enum_stage=s->enum_stage;
    hid_protocol_fallback_count=s->hid_protocol_fallback_count;
    last_transfer_completion=s->last_transfer_completion;
    last_transfer_event_type=s->last_transfer_event_type;
    last_transfer_event_slot=s->last_transfer_event_slot;
    last_transfer_residual=s->last_transfer_residual;
    last_transfer_event_seen=s->last_transfer_event_seen;
    last_protocol_completion=s->last_protocol_completion;
    last_command_failed=s->last_command_failed;
    last_command_event_seen=s->last_command_event_seen;
    last_command_type=s->last_command_type;
    last_command_completion=s->last_command_completion;
    last_command_slot=s->last_command_slot;
    last_command_stage=s->last_command_stage;
    active_pci_bus=s->active_pci_bus; active_pci_device=s->active_pci_device;
    active_pci_function=s->active_pci_function;
    hid_dbg_replen=s->hid_dbg_replen; hid_dbg_epsz=s->hid_dbg_epsz;
    hid_dbg_fail=s->hid_dbg_fail; hid_dbg_comp=s->hid_dbg_comp;
    hid_report_count=s->hid_report_count;
    hid_short_packet_count=s->hid_short_packet_count;
    hid_transfer_event_count=s->hid_transfer_event_count;
    hid_transfer_error_count=s->hid_transfer_error_count;
    last_hid_completion=s->last_hid_completion;
    command_index=s->command_index; command_cycle=s->command_cycle;
    event_index=s->event_index; event_cycle=s->event_cycle;
    memcpy(devices,s->devices,sizeof(devices)); device_count=s->device_count;
    memcpy(hid_seen,s->hid_seen,sizeof(hid_seen)); hid_seen_n=s->hid_seen_n;
    cmd_ring=s->cmd_ring; event_ring=s->event_ring; erst=s->erst;
    dcbaa=s->dcbaa;
    memcpy(input_context,s->input_context,sizeof(input_context));
    memcpy(output_context,s->output_context,sizeof(output_context));
    scratchpads=s->scratchpads; scratchpad_count=s->scratchpad_count;
    memcpy(root_port_diag,s->root_port_diag,sizeof(root_port_diag));
}

static int hid_seen_record(uint16_t vid, uint16_t pid, uint8_t subclass,
                           uint8_t proto, uint16_t replen, uint8_t outcome)
{
    if (hid_seen_n >= HID_SEEN_MAX) return -1;
    hid_seen[hid_seen_n].vid = vid;
    hid_seen[hid_seen_n].pid = pid;
    hid_seen[hid_seen_n].subclass = subclass;
    hid_seen[hid_seen_n].proto = proto;
    hid_seen[hid_seen_n].replen = replen;
    hid_seen[hid_seen_n].outcome = outcome;
    return (int)hid_seen_n++;
}

static void hid_seen_outcome(int idx, uint8_t outcome)
{
    if (idx >= 0 && (unsigned int)idx < HID_SEEN_MAX &&
        (unsigned int)idx < hid_seen_n)
        hid_seen[idx].outcome = outcome;
}

unsigned int xhci_hid_seen(uint16_t *vid, uint16_t *pid, uint8_t *sub,
                           uint8_t *proto, uint16_t *replen, uint8_t *out,
                           unsigned int max)
{
    unsigned int n = 0;
    if (!vid || !pid || !sub || !proto || !replen || !out) return 0;
    if (!xhci_state_count) {
        for (unsigned int i = 0; i < hid_seen_n && n < max; i++) {
            vid[n]=hid_seen[i].vid; pid[n]=hid_seen[i].pid;
            sub[n]=hid_seen[i].subclass; proto[n]=hid_seen[i].proto;
            replen[n]=hid_seen[i].replen; out[n]=hid_seen[i].outcome; n++;
        }
        return n;
    }
    for (unsigned int c = 0; c < xhci_state_count && n < max; c++) {
        const xhci_state_t *s = &xhci_states[c];
        for (unsigned int i = 0; i < s->hid_seen_n && n < max; i++) {
            vid[n]=s->hid_seen[i].vid; pid[n]=s->hid_seen[i].pid;
            sub[n]=s->hid_seen[i].subclass; proto[n]=s->hid_seen[i].proto;
            replen[n]=s->hid_seen[i].replen;
            out[n]=s->hid_seen[i].outcome; n++;
        }
    }
    return n;
}

void xhci_hid_dbg(uint16_t *replen, uint8_t *epsz, uint32_t *comp,
                  uint8_t *fail)
{
    uint16_t r=hid_dbg_replen; uint8_t e=hid_dbg_epsz, f=hid_dbg_fail;
    uint32_t c=hid_dbg_comp;
    if (xhci_state_count) {
        const xhci_state_t *s=&xhci_states[xhci_state_count-1];
        r=s->hid_dbg_replen; e=s->hid_dbg_epsz;
        c=s->hid_dbg_comp; f=s->hid_dbg_fail;
    }
    if (replen) *replen=r;
    if (epsz) *epsz=e;
    if (comp) *comp=c;
    if (fail) *fail=f;
}

unsigned int xhci_hid_info(uint16_t *vid, uint16_t *pid, uint8_t *proto,
                           uint8_t *rsize, unsigned int max)
{
    unsigned int n = 0;
    if (!vid || !pid || !proto || !rsize) return 0;
    if (!xhci_state_count) {
        for (unsigned int i=0;i<device_count && n<max;i++) {
            if (!devices[i].configured) continue;
            vid[n]=devices[i].vendor; pid[n]=devices[i].product;
            proto[n]=devices[i].protocol; rsize[n]=devices[i].report_size; n++;
        }
        return n;
    }
    for (unsigned int c=0;c<xhci_state_count && n<max;c++) {
        const xhci_state_t *s=&xhci_states[c];
        for (unsigned int i=0;i<s->device_count && n<max;i++) {
            const xhci_device_t *d=&s->devices[i];
            if (!d->configured) continue;
            vid[n]=d->vendor; pid[n]=d->product;
            proto[n]=d->protocol; rsize[n]=d->report_size; n++;
        }
    }
    return n;
}

// Estesa con flag assoluto: (vid,pid,proto,rsize,abs).
unsigned int xhci_hid_info_abs(uint16_t *vid, uint16_t *pid, uint8_t *proto,
                               uint8_t *rsize, uint8_t *is_abs,
                               unsigned int max)
{
    unsigned int n = 0;
    if (!vid || !pid || !proto || !rsize || !is_abs) return 0;
    if (!xhci_state_count) {
        for (unsigned int i=0;i<device_count && n<max;i++) {
            if (!devices[i].configured) continue;
            vid[n]=devices[i].vendor; pid[n]=devices[i].product;
            proto[n]=devices[i].protocol; rsize[n]=devices[i].report_size;
            is_abs[n]=devices[i].abs_mouse; n++;
        }
        return n;
    }
    for (unsigned int c=0;c<xhci_state_count && n<max;c++) {
        const xhci_state_t *s=&xhci_states[c];
        for (unsigned int i=0;i<s->device_count && n<max;i++) {
            const xhci_device_t *d=&s->devices[i];
            if (!d->configured) continue;
            vid[n]=d->vendor; pid[n]=d->product;
            proto[n]=d->protocol; rsize[n]=d->report_size;
            is_abs[n]=d->abs_mouse; n++;
        }
    }
    return n;
}

static uint32_t pci_read(uint8_t b, uint8_t d, uint8_t f, uint8_t off)
{
    outl(PCI_ADDR, 0x80000000u | ((uint32_t)b << 16) |
         ((uint32_t)d << 11) | ((uint32_t)f << 8) | (off & 0xFC));
    return inl(PCI_DATA);
}
static void pci_enable_memory(uint8_t b, uint8_t d, uint8_t f)
{
    uint32_t address=0x80000000u|((uint32_t)b<<16)|((uint32_t)d<<11)|
        ((uint32_t)f<<8)|0x04u;
    outl(PCI_ADDR,address);
    uint16_t command_reg=inw(PCI_DATA);
    outw(PCI_DATA,(uint16_t)(command_reg|2u)); // Memory Space.
}
static void pci_enable_dma(uint8_t b, uint8_t d, uint8_t f)
{
    uint32_t address=0x80000000u|((uint32_t)b<<16)|((uint32_t)d<<11)|
        ((uint32_t)f<<8)|0x04u;
    outl(PCI_ADDR,address);
    uint16_t command_reg=inw(PCI_DATA);
    outw(PCI_DATA,(uint16_t)(command_reg|6u)); // Memory Space + Bus Master.
}
static uint32_t rd32(volatile uint8_t *p, uint32_t off)
{ return *(volatile uint32_t *)(p + off); }
static void wr32(volatile uint8_t *p, uint32_t off, uint32_t v)
{ *(volatile uint32_t *)(p + off) = v; }
static void wr64(volatile uint8_t *p, uint32_t off, uint64_t v)
{ *(volatile uint64_t *)(p + off) = v; }

// Conta le porte root con device collegato su un controller candidato.
static unsigned int xhci_connected_ports(uint8_t b, uint8_t d, uint8_t f,
                                         uint32_t bar, uint32_t *port_count)
{
    if (port_count) *port_count = 0;
    if (bar & 1u) return 0;
    uint64_t base = bar & 0xFFFFFFF0u;
    if (((bar >> 1) & 3u) == 2u)
        base |= (uint64_t)pci_read(b,d,f,0x14) << 32;
    if (!base) return 0;
    if (!paging_is_low(base, 4u * 1024u * 1024u))
        paging_map_range(base, 4u * 1024u * 1024u);
    pci_enable_memory(b,d,f);
    volatile uint8_t *candidate = (volatile uint8_t *)(uintptr_t)base;
    uint32_t ports = (rd32(candidate,4) >> 24) & 0xFFu;
    if (ports > XHCI_MAX_PORTS) ports = XHCI_MAX_PORTS;
    if (port_count) *port_count = ports;
    volatile uint8_t *candidate_op = candidate + candidate[0];
    // In questa fase stiamo solo scegliendo l'ordine dei controller. Non
    // toccare PORTSC prima dell'ownership handoff: PP viene impostato durante
    // l'inizializzazione vera, dopo aver consegnato il controller all'OS.
    unsigned int connected = 0;
    for (uint32_t port = 1; port <= ports; port++)
        if (rd32(candidate_op, 0x400 + (port - 1) * 0x10) & 1u)
            connected++;
    return connected;
}

// Alloca memoria DMA allineata, che non attraversa un confine di `boundary`
// byte (xHCI: i buffer dati non devono scavalcare i 64 KiB, i context non
// devono scavalcare i 4 KiB). La memoria e' azzerata e sta sotto i 4 GiB.
static void *dma_alloc_b(size_t size, size_t alignment, size_t boundary)
{
    size_t total = size + alignment + (boundary ? size : 0);
    uintptr_t p = (uintptr_t)malloc(total);
    if (!p) return NULL;
    p = (p + alignment - 1) & ~(uintptr_t)(alignment - 1);
    if (boundary && size <= boundary &&
        (p & (boundary - 1)) + size > boundary)
        p = (p + boundary - 1) & ~(uintptr_t)(boundary - 1);
    if (p > 0xFFFFFFFFu || p + size > 0x100000000ull) return NULL;
    memset((void *)p, 0, size);
    return (void *)p;
}

static void *dma_alloc(size_t size, size_t alignment)
{
    return dma_alloc_b(size, alignment, 0x10000);
}

static xhci_trb_t *cmd_ring;
static xhci_trb_t *event_ring;
static xhci_erst_t *erst;
static uint64_t *dcbaa;
static uint8_t *input_context[XHCI_MAX_SLOTS];
static uint8_t *output_context[XHCI_MAX_SLOTS];
static uint64_t *scratchpads;
static uint32_t scratchpad_count;

static void event_advance(void)
{
    event_index++;
    if (event_index == XHCI_EVENT_SIZE) { event_index = 0; event_cycle ^= 1; }
    wr64(runtime, 0x38, (uint64_t)&event_ring[event_index] | 8u);
}

static xhci_trb_t event_snapshot(void)
{
    volatile uint32_t *src=(volatile uint32_t *)&event_ring[event_index];
    xhci_trb_t copy;
    copy.p0=src[0]; copy.p1=src[1]; copy.status=src[2]; copy.control=src[3];
    __asm__ volatile("" ::: "memory");
    return copy;
}

static bool take_event(uint8_t type, uint8_t slot, xhci_trb_t *out)
{
    // Un limite in giri CPU scadeva in meno di un millisecondo sui portatili
    // moderni: troppo presto per trasferimenti EP0 USB reali, specie low-speed.
    // Attendi fino a un secondo reale, condiviso tra tutti gli eventi inattesi.
    uint64_t start = xhci_rdtsc();
    uint64_t timeout = xhci_tsc_hz();
    while ((xhci_rdtsc() - start) < timeout) {
        volatile uint32_t *e = (volatile uint32_t *)&event_ring[event_index];
        if ((e[3] & 1) != event_cycle) {
            __asm__ volatile("pause");
            continue;
        }
        xhci_trb_t copy = event_snapshot();
        event_advance();
        // Un report HID che arriva mentre aspettiamo un comando non va perso.
        if (((copy.control >> 10) & 0x3F) == 32 && type != 32)
            hid_handle_transfer_event(&copy);
        if (((copy.control >> 10) & 0x3F) == type &&
            (!slot || (uint8_t)(copy.control >> 24) == slot)) {
            if (out) *out = copy;
            return true;
        }
        __asm__ volatile("pause");
    }
    return false;
}

static void ring_doorbell(uint8_t slot, uint8_t target)
{ wr32(doorbells, (uint32_t)slot * 4, target); }

static bool command(uint32_t p0, uint32_t p1, uint32_t status,
                    uint32_t control, xhci_trb_t *event)
{
    uint8_t command_type = (uint8_t)((control >> 10) & 0x3Fu);
    xhci_trb_t *t = &cmd_ring[command_index];
    t->p0 = p0; t->p1 = p1; t->status = status;
    t->control = (control & ~1u) | command_cycle;
    __asm__ volatile("mfence" ::: "memory");
    command_index++;
    if (command_index == XHCI_RING_SIZE - 1) {
        t = &cmd_ring[command_index];
        t->p0 = (uint32_t)(uintptr_t)cmd_ring;
        t->p1 = 0; t->status = 0;
        t->control = (6u << 10) | (1u << 1) | command_cycle;
        command_index = 0;
        command_cycle ^= 1;
    }
    wr32(doorbells, 0, 0);
    xhci_trb_t local_event;
    xhci_trb_t *result = event ? event : &local_event;
    bool seen = take_event(33, 0, result);
    uint8_t completion = seen ? (uint8_t)(result->status >> 24) : 0;
    if (!seen || completion != 1) {
        // Conserva l'ultimo comando fallito: i comandi successivi (per
        // esempio Disable Slot durante il recupero) non cancellano la causa.
        last_command_failed = true;
        last_command_event_seen = seen;
        last_command_type = command_type;
        last_command_completion = completion;
        last_command_slot = seen ? (uint8_t)(result->control >> 24) : 0;
        last_command_stage = enum_stage;
        return false;
    }
    return true;
}

// Aspetta il Transfer Event di UNA richiesta di controllo: deve essere dello
// slot giusto e puntare a uno dei TRB appena messi in coda (first..last).
// Gli eventi vecchi (di richieste scadute) vengono scartati, quelli degli
// altri slot (tastiere/mouse gia' attivi) vengono girati al gestore HID.
static bool take_transfer_event(uint8_t slot, uint64_t first, uint64_t last,
                                uint32_t timeout_ms, xhci_trb_t *out)
{
    uint64_t start = xhci_rdtsc();
    uint64_t timeout = (xhci_tsc_hz() / 1000ull) * timeout_ms;
    while ((xhci_rdtsc() - start) < timeout) {
        volatile uint32_t *e = (volatile uint32_t *)&event_ring[event_index];
        if ((e[3] & 1) != event_cycle) {
            __asm__ volatile("pause");
            continue;
        }
        xhci_trb_t copy = event_snapshot();
        event_advance();
        if (((copy.control >> 10) & 0x3F) != 32) continue;
        if ((uint8_t)(copy.control >> 24) != slot) {
            hid_handle_transfer_event(&copy);
            continue;
        }
        uint64_t ptr = ((uint64_t)copy.p1 << 32) | copy.p0;
        if (ptr < first || ptr > last) continue;
        if (out) *out = copy;
        return true;
    }
    return false;
}

// Stato di un endpoint letto dall'Output Context (0 spento, 1 attivo,
// 2 bloccato (halted), 3 fermo, 4 errore).
static uint8_t ep_state(uint8_t slot, uint8_t dci)
{
    volatile uint32_t *c = (volatile uint32_t *)
        (output_context[slot - 1] + (uint32_t)context_size * dci);
    return (uint8_t)(c[0] & 7u);
}

// Rimette in sesto un endpoint dopo un errore o un timeout: lo ferma, lo
// sblocca (Reset Endpoint) e gli dice da dove riprendere (Set TR Dequeue
// Pointer). Senza questo, un solo STALL bloccherebbe l'endpoint per sempre.
static void ep_recover(uint8_t slot, uint8_t dci, xhci_trb_t *ring,
                       unsigned int prod, uint8_t cycle)
{
    xhci_trb_t e;
    uint32_t who = ((uint32_t)dci << 16) | ((uint32_t)slot << 24);
    if (ep_state(slot, dci) == 1)
        (void)command(0, 0, 0, (15u << 10) | who, &e); // Stop Endpoint
    uint8_t st = ep_state(slot, dci);
    if (st == 2 || st == 4)
        (void)command(0, 0, 0, (14u << 10) | who, &e); // Reset Endpoint
    uint64_t deq = (uint64_t)(uintptr_t)&ring[prod] | (uint64_t)(cycle & 1u);
    (void)command((uint32_t)deq, (uint32_t)(deq >> 32), 0,
                  (16u << 10) | who, &e); // Set TR Dequeue Pointer
}

static bool control_transfer(xhci_device_t *dev, uint8_t request_type,
                             uint8_t request, uint16_t value, uint16_t index,
                             uint8_t *data, uint16_t length)
{
    xhci_trb_t *ring = (xhci_trb_t *)dev->ep0_ring;
    unsigned int needed = length ? 3 : 2;
    bool dir_in = (request_type & 0x80) != 0;
    // L'ultimo posto dell'anello e' riservato al Link TRB. Se la richiesta non
    // entra nello spazio rimasto, il Link va messo SUBITO dopo l'ultimo TRB
    // usato (non in fondo all'anello): il controller legge i TRB uno dopo
    // l'altro e si fermerebbe sul primo posto vuoto, senza mai arrivare in fondo.
    if (dev->ep0_prod + needed > XHCI_EP0_RING_SIZE - 1) {
        xhci_trb_t *link = &ring[dev->ep0_prod];
        link->p0 = (uint32_t)(uintptr_t)ring;
        link->p1 = (uint32_t)((uintptr_t)ring >> 32);
        link->status = 0;
        __asm__ volatile("mfence" ::: "memory");
        link->control = (6u << 10) | (1u << 1) | dev->ep0_cycle;
        dev->ep0_prod = 0;
        dev->ep0_cycle ^= 1;
    }
    unsigned int first = dev->ep0_prod;
    unsigned int n = first;
    uint8_t cycle = dev->ep0_cycle;
    uint64_t setup = (uint64_t)request_type | ((uint64_t)request << 8) |
        ((uint64_t)value << 16) | ((uint64_t)index << 32) |
        ((uint64_t)length << 48);
    // Setup Stage: dati immediati (IDT). Niente bit Chain: Setup, Data e
    // Status sono tre fasi separate, il Chain le fonderebbe in un solo TD.
    ring[n].p0 = (uint32_t)setup;
    ring[n].p1 = (uint32_t)(setup >> 32);
    ring[n].status = 8;
    ring[n].control = (2u << 10) | (1u << 6) | cycle |
        (length ? ((dir_in ? 3u : 2u) << 16) : 0);
    n++;
    if (length) {
        ring[n].p0 = (uint32_t)(uintptr_t)data;
        ring[n].p1 = (uint32_t)((uintptr_t)data >> 32);
        ring[n].status = length;
        ring[n].control = (3u << 10) | (dir_in ? (1u << 16) : 0) | cycle;
        n++;
    }
    // Status Stage: direzione opposta ai dati, IOC per avere l'evento.
    ring[n].p0 = ring[n].p1 = ring[n].status = 0;
    ring[n].control = (4u << 10) | (1u << 5) |
        ((!length || !dir_in) ? (1u << 16) : 0) | cycle;
    unsigned int last = n;
    dev->ep0_prod = (uint16_t)(n + 1);

    last_transfer_completion = 0;
    last_transfer_event_seen = false;
    last_transfer_event_type = 0;
    last_transfer_event_slot = 0;
    last_transfer_residual = 0;
    __asm__ volatile("mfence" ::: "memory");
    ring_doorbell(dev->slot, 1);

    xhci_trb_t event;
    if (!take_transfer_event(dev->slot, (uint64_t)(uintptr_t)&ring[first],
                             (uint64_t)(uintptr_t)&ring[last],
                             XHCI_EP0_TIMEOUT_MS, &event)) {
        // Nessuna risposta: rimetti in ordine EP0 per le richieste dopo.
        ep_recover(dev->slot, 1, ring, dev->ep0_prod, dev->ep0_cycle);
        return false;
    }
    last_transfer_event_seen = true;
    last_transfer_event_type = (uint8_t)((event.control >> 10) & 0x3Fu);
    last_transfer_event_slot = (uint8_t)(event.control >> 24);
    last_transfer_completion = (uint8_t)(event.status >> 24);
    last_transfer_residual = event.status & 0xFFFFFFu;
    // 1 = successo, 13 = pacchetto corto (il device ha mandato meno byte).
    if (last_transfer_completion == 1 || last_transfer_completion == 13)
        return true;
    ep_recover(dev->slot, 1, ring, dev->ep0_prod, dev->ep0_cycle);
    return false;
}

static bool setup_ep0(xhci_device_t *dev)
{
    uint8_t *in = input_context[dev->slot - 1];
    memset(in, 0, XHCI_CTX_MAX * 33);
    uint32_t *ctl = (uint32_t *)in;
    ctl[1] = 3; // Add slot context and EP0 context.
    uint32_t *slot = (uint32_t *)(in + context_size);
    slot[0] = (dev->route_string & 0xFFFFFu) |
              ((uint32_t)dev->speed << 20) | (1u << 27);
    slot[1] = (uint32_t)dev->port << 16;
    // xHCI needs the high-speed transaction translator for low/full-speed
    // devices behind a high-speed hub.
    if (dev->speed <= 2 && dev->tt_hub_slot)
        slot[2] = dev->tt_hub_slot | ((uint32_t)dev->tt_port << 8);
    uint32_t *ep0 = (uint32_t *)(in + context_size * 2);
    ep0[1] = (3u << 1) | (4u << 3) | ((uint32_t)dev->packet_size << 16);
    ep0[2] = (uint32_t)(uintptr_t)dev->ep0_ring | 1u;
    ep0[3] = 0;
    ep0[4] = 8;
    xhci_trb_t e;
    if (!command((uint32_t)(uintptr_t)in, (uint32_t)((uintptr_t)in >> 32), 0,
                 (11u << 10) | ((uint32_t)dev->slot << 24), &e)) return false;
    return true;
}

static bool get_descriptor(xhci_device_t *dev, uint8_t type, uint8_t index,
                           uint16_t lang, uint8_t *buf, uint16_t len)
{
    return control_transfer(dev, 0x80, 6,
        (uint16_t)(((uint16_t)type << 8) | index), lang, buf, len);
}

// USB richiede di leggere prima gli 8 byte iniziali del device descriptor:
// bMaxPacketSize0 serve a configurare EP0 prima di chiedere i descrittori
// completi. Questo deve precedere anche il probe degli hub.
static bool prepare_ep0_packet_size(xhci_device_t *dev)
{
    uint8_t *tmp = dma_alloc(64, 64);
    if (!tmp) {
        enum_stage = "buffer descriptor iniziale";
        return false;
    }
    enum_stage = "descriptor device (8 byte)";
    if (!get_descriptor(dev, 1, 0, 0, tmp, 8)) return false;

    uint16_t new_packet = tmp[7];
    // USB 3.x codifica 512 byte come esponente 9 in bMaxPacketSize0.
    if (dev->speed >= 4) new_packet = 512;
    else if (new_packet != 8 && new_packet != 16 && new_packet != 32 &&
             new_packet != 64) new_packet = dev->packet_size;
    // Se il contesto EP0 ha gia' la dimensione giusta non serve il comando.
    if (new_packet == dev->packet_size) return true;
    dev->packet_size = new_packet;

    uint8_t *in = input_context[dev->slot - 1];
    memset(in, 0, XHCI_CTX_MAX * 33);
    ((uint32_t *)in)[1] = 2u; // Add EP0 context (DCI 1).
    uint32_t *slot = (uint32_t *)(in + context_size);
    memcpy(slot, output_context[dev->slot - 1], context_size);
    uint32_t *ep0 = (uint32_t *)(in + context_size * 2);
    memcpy(ep0, output_context[dev->slot - 1] + context_size, context_size);
    ep0[1] = (ep0[1] & 0x0000FFFFu) | ((uint32_t)dev->packet_size << 16);

    xhci_trb_t event;
    enum_stage = "aggiornamento contesto EP0";
    return command((uint32_t)(uintptr_t)in,
                   (uint32_t)((uintptr_t)in >> 32), 0,
                   (13u << 10) | ((uint32_t)dev->slot << 24), &event);
}

static bool configure_hid(xhci_device_t *dev, const uint8_t *buf,
                          uint16_t total)
{
    uint8_t *in = input_context[dev->slot - 1];
    uint32_t *slot;
    xhci_trb_t e;
    uint8_t config_value = buf[5];
    uint8_t iface = 0xFF, subclass = 0xFF, protocol = 0;
    uint8_t epaddr = 0, packet = 0, interval = 1;
    uint16_t packet16 = 0;
    uint16_t hid_rep_len = 0;
    for (unsigned int p = 0; p + 2 <= total;) {
        uint8_t size = buf[p], type = buf[p + 1];
        if (size < 2 || p + size > total) break;
        if (type == 4) { iface = 0xFF; subclass = 0xFF; hid_rep_len = 0; }
        if (type == 4 && size >= 9 && buf[p + 5] == 3)
        {
            print_str("HIDIF: subclass=");
            xhci_print_num(buf[p + 6]);
            print_str(" proto=");
            xhci_print_num(buf[p + 7]);
            print_str("\n");
        }
        if (type == 4 && size >= 9 && buf[p + 5] == 3 &&
            ((buf[p + 6] == 1 &&
              (buf[p + 7] == 1 || buf[p + 7] == 2)) ||
             (buf[p + 6] == 0 &&
              (buf[p + 7] == 0 || buf[p + 7] == 2)))) {
            iface = buf[p + 2]; subclass = buf[p + 6]; protocol = buf[p + 7];
        } else if (type == 0x21 && size >= 9 && iface != 0xFF && !hid_rep_len) {
            hid_rep_len = (uint16_t)(buf[p + 7] | (buf[p + 8] << 8));
        } else if (type == 5 && size >= 7 && iface != 0xFF &&
                   (buf[p + 2] & 0x80) && (buf[p + 3] & 3) == 3) {
            epaddr = buf[p + 2];
            packet16 = (uint16_t)((buf[p + 4] | (buf[p + 5] << 8)) & 0x7FF);
            packet = packet16 > 255 ? 255 : (uint8_t)packet16;
            interval = buf[p + 6]; break;
        }
        p += size;
    }
    enum_stage = "ricerca interfaccia HID boot";
    if (iface == 0xFF || !epaddr || !packet)
    {
        // Dispositivo enumerato bene ma senza tastiera/mouse (webcam,
        // Bluetooth, lettore schede...): lo ignoriamo, non e' un errore.
        hid_seen_record(dev->vendor, dev->product, subclass, protocol,
                        hid_rep_len, 4);
        return true;
    }
    int seen_idx = hid_seen_record(dev->vendor, dev->product, subclass,
                                   protocol, hid_rep_len, 3);
    enum_stage = "SET_CONFIGURATION";
    if (!control_transfer(dev, 0, 9, config_value, 0, NULL, 0)) return false;
    dev->interface_number = iface; dev->protocol = protocol;
    dev->subclass = subclass;
    dev->endpoint_address = epaddr; dev->report_size = packet;
    dev->dci = (uint8_t)(2 * (epaddr & 0x0F) + 1);

    // SET_PROTOCOL boot solo per i boot veri. I non-boot (tablet) restano
    // in report protocol e vengono interpretati dal descriptor.
    if (subclass == 1) {
    enum_stage = "SET_PROTOCOL HID boot";
    if (!control_transfer(dev, 0x21, 0x0B, 0, iface, NULL, 0)) {
        hid_protocol_fallback_count++;
        last_protocol_completion = last_transfer_completion;
    }
    }

    // Puntatore non-boot (subclass 0): aggancia solo se il descriptor
    // descrive X/Y ASSOLUTI, senno' resta fuori (come prima). Le tastiere
    // restano solo boot (protocol 1 + subclass 1).
    if (protocol != 1 && !(protocol == 2 && subclass == 1)) {
        print_str("HIDPTR: subclass=");
        xhci_print_num(subclass);
        print_str(" proto=");
        xhci_print_num(protocol);
        print_str(" replen=");
        xhci_print_num(hid_rep_len);
        print_str("\n");
        enum_stage = "tablet assoluto (report descriptor)";
        if (protocol > 2 || !hid_attach_absolute(dev, hid_rep_len))
        {
            hid_seen_outcome(seen_idx, hid_abs_fail == 1 ? 5 : 6);
            return false;
        }
        dev->protocol = 2; // instrada i report al parser mouse
    }

    enum_stage = "allocazione ring HID";
    uint8_t *ep_ring_mem = dma_alloc(sizeof(xhci_trb_t) * XHCI_RING_SIZE,
                                     XHCI_RING_ALIGNMENT);
    dev->hid_ring = ep_ring_mem;
    dev->report = dma_alloc(packet, 64);
    if (!dev->hid_ring || !dev->report) return false;
    dev->hid_prod = 0; dev->hid_cycle = 1;

    memset(in, 0, XHCI_CTX_MAX * 33);
    ((uint32_t *)in)[1] = (1u | (1u << dev->dci));
    slot = (uint32_t *)(in + context_size);
    memcpy(slot, output_context[dev->slot - 1], context_size);
    slot[0] = (slot[0] & ~(0x1Fu << 27)) | ((uint32_t)dev->dci << 27);
    uint32_t *ep = (uint32_t *)(in + context_size * (dev->dci + 1));
    unsigned int xinterval;
    if (dev->speed >= 3) xinterval = interval ? interval - 1 : 0;
    else {
        xinterval = 3;
        unsigned int frames = interval ? interval : 1;
        while (frames > 1 && xinterval < 15) { frames = (frames + 1) >> 1; xinterval++; }
    }
    ep[0] = (xinterval & 0xFF) << 16;
    ep[1] = (3u << 1) | (7u << 3) | ((uint32_t)packet16 << 16);
    ep[2] = (uint32_t)(uintptr_t)dev->hid_ring | 1u;
    // Average TRB length (bit 15:0) e Max ESIT Payload (bit 31:16): i
    // controller Intel vogliono il secondo diverso da zero per gli endpoint
    // a interrupt, altrimenti possono rifiutare o ignorare l'endpoint.
    ep[4] = (uint32_t)packet16 | ((uint32_t)packet16 << 16);
    enum_stage = "configurazione endpoint HID";
    if (!command((uint32_t)(uintptr_t)in, (uint32_t)((uintptr_t)in >> 32), 0,
                 (12u << 10) | ((uint32_t)dev->slot << 24), &e)) return false;
    dev->configured = 1;
    hid_seen_outcome(seen_idx, dev->abs_mouse ?
                                (hid_abs_assumed ? 7 : 2) :
                                (dev->protocol == 1 ? 0 : 1));
    return true;
}

static bool enumerate_device(uint8_t root_port, uint8_t speed,
                             uint32_t route, uint8_t parent_slot,
                             uint8_t parent_port, uint8_t depth,
                             uint8_t tt_hub_slot, uint8_t tt_port);
static void enumerate_hub_ports(xhci_device_t *hub);

static uint64_t xhci_tsc_hz(void)
{
    static uint64_t cached;
    if (cached) return cached;
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                     : "a"(0), "c"(0));
    uint32_t max_leaf = a;
    if (max_leaf >= 0x15) {
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                         : "a"(0x15), "c"(0));
        if (a && b && c) cached = ((uint64_t)c * b) / a;
    }
    if (!cached && max_leaf >= 0x16) {
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                         : "a"(0x16), "c"(0));
        if (a) cached = (uint64_t)a * 1000000ull;
    }
    // Fallback conservativo quando la CPU non pubblica la frequenza TSC.
    if (!cached) cached = 6000000000ull;
    return cached;
}

static uint64_t xhci_rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static void xhci_delay_ms(uint32_t ms)
{
    uint64_t ticks = (xhci_tsc_hz() / 1000ull) * ms;
    uint64_t start = xhci_rdtsc();
    while (xhci_rdtsc() - start < ticks)
        __asm__ volatile("pause");
}

// Accende le porte xHCI controllabili prima di cercare il bit CCS. Su alcuni
// firmware il controller arriva all'OS con PP=0, quindi cercare prima i device
// li rende invisibili per sempre. PORTSC e' W1C sui bit di cambio: scriviamo
// solo PP e i bit di cambio osservati.
static bool xhci_power_root_ports(volatile uint8_t *op_regs,
                                  uint32_t ports, bool power_control)
{
    if (!op_regs || !power_control) return false;
    if (ports > XHCI_MAX_PORTS) ports = XHCI_MAX_PORTS;
    bool changed = false;
    for (uint32_t port = 1; port <= ports; ++port) {
        uint32_t offset = 0x400 + (port - 1) * 0x10;
        uint32_t portsc = rd32(op_regs, offset);
        if (!(portsc & (1u << 9))) {
            uint32_t changes = portsc & (0x7Fu << 17);
            wr32(op_regs, offset, (1u << 9) | changes);
            changed = true;
        }
    }
    return changed;
}

static bool hub_set_feature(xhci_device_t *hub, uint16_t feature,
                            uint16_t port)
{
    return control_transfer(hub, 0x23, 3, feature, port, NULL, 0);
}

static void hub_clear_feature(xhci_device_t *hub, uint16_t feature,
                              uint16_t port)
{
    (void)control_transfer(hub, 0x23, 1, feature, port, NULL, 0);
}

static bool hub_get_port_status(xhci_device_t *hub, uint16_t port,
                                uint8_t *status)
{
    return status && control_transfer(hub, 0xA3, 0, 0, port, status, 4);
}

// Prepara gli hub USB 2.0 e SuperSpeed per l'enumerazione delle porte figlie.
static bool device_is_hub(const uint8_t *devdesc, const uint8_t *cfg,
                          uint16_t total)
{
    if (devdesc[4] == 9) return true;
    for (unsigned int p = 0; p + 2 <= total;) {
        uint8_t size = cfg[p], type = cfg[p + 1];
        if (size < 2 || p + size > total) break;
        if (type == 4 && size >= 9 && cfg[p + 5] == 9) return true;
        p += size;
    }
    return false;
}

static bool configure_hub(xhci_device_t *dev, const uint8_t *devdesc,
                          const uint8_t *cfg)
{
    enum_stage = "probe hub descriptor";
    uint8_t *tmp = dma_alloc(128, 64);
    if (!tmp) return false;
    uint8_t device_protocol = devdesc[6];
    uint8_t config_value = cfg[5];
    uint8_t desc_type = dev->speed >= 4 ? 0x2A : 0x29;
    enum_stage = "descrittore hub class";
    if (!control_transfer(dev, 0xA0, 6, (uint16_t)((uint16_t)desc_type << 8),
                          0, tmp, 7)) return false;
    uint8_t ports = tmp[2];
    uint16_t characteristics = (uint16_t)(tmp[3] | ((uint16_t)tmp[4] << 8));
    uint16_t power_good_ms = (uint16_t)tmp[5] * 2u;
    if (!ports) return false;

    enum_stage = "SET_CONFIGURATION hub";
    if (!control_transfer(dev, 0, 9, config_value, 0, NULL, 0)) return false;

    // Il controller deve sapere che questo slot e' un hub e quante porte ha.
    uint8_t *in = input_context[dev->slot - 1];
    memset(in, 0, XHCI_CTX_MAX * 33);
    ((uint32_t *)in)[1] = 1u; // A0: Slot Context.
    uint32_t *slot = (uint32_t *)(in + context_size);
    memcpy(slot, output_context[dev->slot - 1], context_size);
    slot[0] |= 1u << 26; // Hub.
    if (device_protocol == 2) slot[0] |= 1u << 25; // Multi-TT.
    slot[1] = (slot[1] & 0x00FFFFFFu) | ((uint32_t)ports << 24);
    slot[2] = (slot[2] & ~(3u << 16)) |
              ((uint32_t)((characteristics >> 5) & 3u) << 16);
    xhci_trb_t event;
    enum_stage = "Configure Endpoint hub";
    if (!command((uint32_t)(uintptr_t)in, (uint32_t)((uintptr_t)in >> 32), 0,
                 (12u << 10) | ((uint32_t)dev->slot << 24), &event)) return false;

    dev->is_hub = 1;
    hub_device_count++;
    dev->hub_ports = ports > 15 ? 15 : ports;
    dev->hub_protocol = device_protocol;
    dev->hub_ttt = (uint8_t)((characteristics >> 5) & 3u);
    enum_stage = "alimentazione porte hub";
    if ((characteristics & 3u) != 2u)
        for (uint16_t port = 1; port <= dev->hub_ports; port++)
            (void)hub_set_feature(dev, 8, port); // PORT_POWER
    xhci_delay_ms((uint32_t)power_good_ms + 20u);
    return true;
}

// Libera lo slot di un device che non siamo riusciti a enumerare.
static void disable_slot(const xhci_device_t *dev)
{
    xhci_trb_t e;
    (void)command(0, 0, 0, (10u << 10) | ((uint32_t)dev->slot << 24), &e);
}

// Dopo Address Device: dimensione pacchetto EP0, descrittori, poi hub o HID.
static bool enumerate_slot(xhci_device_t *dev)
{
    enum_stage = "allocazione ring EP0";
    dev->ep0_ring = dma_alloc(sizeof(xhci_trb_t) * XHCI_EP0_RING_SIZE, 64);
    if (!dev->ep0_ring) return false;
    enum_stage = "Address Device";
    if (!setup_ep0(dev)) return false;
    // USB: il device ha bisogno di qualche ms dopo SET_ADDRESS.
    xhci_delay_ms(10);
    if (!prepare_ep0_packet_size(dev)) return false;

    enum_stage = "allocazione buffer descriptor";
    uint8_t *devdesc = dma_alloc(64, 64);
    uint8_t *hdr = dma_alloc(64, 64);
    uint8_t *cfg = dma_alloc(1024, 64);
    if (!devdesc || !hdr || !cfg) return false;
    enum_stage = "descriptor device completo";
    if (!get_descriptor(dev, 1, 0, 0, devdesc, 18)) return false;
    dev->vendor = (uint16_t)(devdesc[8] | (devdesc[9] << 8));
    dev->product = (uint16_t)(devdesc[10] | (devdesc[11] << 8));
    enum_stage = "header configurazione";
    if (!get_descriptor(dev, 2, 0, 0, hdr, 9)) return false;
    uint16_t total = (uint16_t)(hdr[2] | ((uint16_t)hdr[3] << 8));
    enum_stage = "descriptor configurazione";
    if (total < 9 || total > 1024 ||
        !get_descriptor(dev, 2, 0, 0, cfg, total)) return false;

    if (device_is_hub(devdesc, cfg, total)) {
        if (!configure_hub(dev, devdesc, cfg)) return false;
        enumerate_hub_ports(dev);
        return true;
    }
    return configure_hid(dev, cfg, total);
}

static bool enumerate_device(uint8_t root_port, uint8_t speed,
                             uint32_t route, uint8_t parent_slot,
                             uint8_t parent_port, uint8_t depth,
                             uint8_t tt_hub_slot, uint8_t tt_port)
{
    if (device_count >= XHCI_MAX_SLOTS || device_count >= max_slots) return false;
    xhci_trb_t event;
    enum_stage = "Enable Slot";
    if (!command(0, 0, 0, 9u << 10, &event)) return false;
    uint8_t slotid = (uint8_t)(event.control >> 24);
    if (!slotid || slotid > XHCI_MAX_SLOTS || slotid > max_slots) return false;
    xhci_device_t *dev = &devices[device_count++];
    memset(dev, 0, sizeof(*dev));
    dev->slot = slotid; dev->port = root_port; dev->speed = speed;
    dev->route_string = route & 0xFFFFFu;
    dev->parent_hub_slot = parent_slot; dev->parent_port = parent_port;
    dev->hub_depth = depth; dev->tt_hub_slot = tt_hub_slot; dev->tt_port = tt_port;
    dev->ep0_cycle = 1;
    // Prima del descrittore iniziale, USB 1.x usa EP0 da 8 byte sia a bassa
    // sia a piena velocita'. High-Speed parte da 64 e SuperSpeed da 512;
    // prepare_ep0_packet_size() applica poi il valore dichiarato dal device.
    // Speed ID xHCI: 1=Full, 2=Low, 3=High, 4=Super, 5=SuperSpeedPlus.
    if (speed == 1 || speed == 2) dev->packet_size = 8;
    else if (speed == 3) dev->packet_size = 64;
    else if (speed >= 4 && speed <= 5) dev->packet_size = 512;
    else {
        enum_stage = "velocita' xHCI non valida";
        return false;
    }
    // L'Output Context parte sempre azzerato prima di Address Device.
    memset(output_context[slotid - 1], 0, XHCI_CTX_MAX * 32);
    if (enumerate_slot(dev)) return true;
    // Fallito: libera lo slot cosi' un nuovo tentativo riparte pulito.
    disable_slot(dev);
    device_count--;
    return false;
}

static void enumerate_hub_ports(xhci_device_t *hub)
{
    if (!hub || !hub->is_hub || hub->hub_depth >= XHCI_MAX_HUB_DEPTH) return;
    uint8_t *status = dma_alloc(4, 4);
    if (!status) return;
    for (uint8_t port = 1; port <= hub->hub_ports; port++) {
        enum_stage = "lettura stato porta hub";
        if (!hub_get_port_status(hub, port, status)) continue;
        uint16_t ps = (uint16_t)(status[0] | ((uint16_t)status[1] << 8));
        uint16_t pc = (uint16_t)(status[2] | ((uint16_t)status[3] << 8));
        if (!(ps & 1u)) continue;
        connected_port_count++;
        if (pc & 1u) hub_clear_feature(hub, 16, port); // C_PORT_CONNECTION

        enum_stage = "reset porta hub";
        uint16_t reset_feature = hub->speed >= 4 ? 28 : 4;
        if (!hub_set_feature(hub, reset_feature, port)) continue;
        bool enabled = false;
        for (unsigned int retry = 0; retry < 40; retry++) {
            xhci_delay_ms(2);
            if (!hub_get_port_status(hub, port, status)) break;
            ps = (uint16_t)(status[0] | ((uint16_t)status[1] << 8));
            pc = (uint16_t)(status[2] | ((uint16_t)status[3] << 8));
            if ((ps & 2u) || (pc & (1u << 4))) { enabled = true; break; }
        }
        if (hub->speed >= 4) {
            if (pc & (1u << 5)) hub_clear_feature(hub, 29, port); // C_BH_RESET
        } else if (pc & (1u << 4)) {
            hub_clear_feature(hub, 20, port); // C_PORT_RESET
        }
        if (!enabled) continue;

        // USB 2.0 richiede almeno 10 ms di reset recovery prima della prima
        // richiesta all'indirizzo di default; firmware e QEMU spesso lo
        // mascherano, mentre i dispositivi fisici possono rifiutare EP0.
        xhci_delay_ms(10);
        if (!hub_get_port_status(hub, port, status)) continue;
        ps = (uint16_t)(status[0] | ((uint16_t)status[1] << 8));
        pc = (uint16_t)(status[2] | ((uint16_t)status[3] << 8));
        if (!(ps & 1u) || !(ps & 2u)) continue;

        uint8_t speed;
        if (hub->speed >= 4) {
            uint8_t ss_speed = (uint8_t)((ps >> 10) & 0x0Fu);
            speed = ss_speed >= 4 ? 5 : 4; // SuperSpeedPlus or SuperSpeed.
        } else {
            uint8_t usb2_speed = (uint8_t)((ps >> 10) & 3u);
            speed = (usb2_speed & 1u) ? 2 : ((usb2_speed & 2u) ? 3 : 1);
        }
        if (port > 15) continue; // Route String: four bits per hub tier.
        uint32_t route = hub->route_string |
                         ((uint32_t)port << (hub->hub_depth * 4));
        uint8_t tt_slot = hub->tt_hub_slot, tt_port_number = hub->tt_port;
        if (speed <= 2 && hub->speed == 3) {
            tt_slot = hub->slot;
            tt_port_number = port;
        }
        if (!enumerate_device(hub->port, speed, route, hub->slot, port,
                              (uint8_t)(hub->hub_depth + 1),
                              tt_slot, tt_port_number)) {
            failed_port_count++;
            last_failed_port = hub->port;
            last_failed_stage = enum_stage;
        }
    }
}

// Reset di una porta root. Quando ritorna true la porta e' abilitata e in
// *speed c'e' la velocita' REALE del device, letta DOPO il reset: prima del
// reset il campo velocita' di PORTSC non e' affidabile sui controller veri
// (un device high-speed si presenta come full-speed finche' non finisce il
// reset), e un'errata velocita' nello Slot Context rompe tutti i trasferimenti.
static bool root_port_reset(uint8_t port, bool usb3, uint8_t *speed)
{
    uint32_t off = 0x400 + (uint32_t)(port - 1) * 0x10;
    uint32_t portsc = rd32(op, off);
    uint32_t pp = port_power_control ? (1u << 9) : (portsc & (1u << 9));
    uint32_t reset_bit = 1u << 4; // PR: reset normale
    bool need_reset = true;

    if (usb3) {
        // Le porte SuperSpeed si abilitano da sole quando il link arriva in U0:
        // aspetta fino a 400 ms invece di resettare un link che sta salendo.
        enum_stage = "attesa link SuperSpeed";
        for (unsigned int ms = 0; ms < 400; ms++) {
            portsc = rd32(op, off);
            if (!(portsc & 1u)) {
                enum_stage = "device scollegato durante link SuperSpeed";
                return false;
            }
            if ((portsc & 2u) && ((portsc >> 5) & 0xFu) == 0) {
                need_reset = false;
                break;
            }
            xhci_delay_ms(1);
        }
        if (need_reset) {
            uint32_t pls = (portsc >> 5) & 0xFu;
            // Link Inactive o Compliance Mode: serve il Warm Reset.
            if (pls == 6 || pls == 10) reset_bit = 1u << 31;
        }
    }

    if (need_reset) {
        portsc = rd32(op, off);
        enum_stage = reset_bit == (1u << 31) ?
                     "warm reset porta SuperSpeed" : "reset porta root";
        wr32(op, off, pp | (portsc & PORTSC_CHANGE_BITS) | reset_bit);
        unsigned int limit = reset_bit == (1u << 31) ? 600 : 250;
        bool done = false;
        for (unsigned int ms = 0; ms < limit; ms++) {
            xhci_delay_ms(1);
            portsc = rd32(op, off);
            if (!(portsc & 1u)) {
                enum_stage = "device scollegato durante reset porta";
                return false;
            }
            // Reset finito: PRC (21) o WRC (19) acceso e porta abilitata (PED).
            if ((portsc & ((1u << 21) | (1u << 19))) && (portsc & 2u)) {
                done = true;
                break;
            }
        }
        if (!done) {
            enum_stage = "timeout reset porta root";
            return false;
        }
    }

    // Azzera i bit di cambio (PRC, CSC, ...), poi rileggi lo stato finale.
    portsc = rd32(op, off);
    wr32(op, off, pp | (portsc & PORTSC_CHANGE_BITS));
    portsc = rd32(op, off);
    if (!(portsc & 1u)) {
        enum_stage = "porta scollegata dopo reset";
        return false;
    }
    if (!(portsc & 2u)) {
        enum_stage = "porta non abilitata dopo reset";
        return false;
    }
    uint8_t spd = (uint8_t)((portsc >> 10) & 0xFu);
    if (!spd) {
        enum_stage = "speed ID zero dopo reset";
        return false;
    }
    // Reset recovery time USB 2.0 (TRSTRCY): il device puo' non rispondere
    // prima di 10 ms; ne aspettiamo 20 per sicurezza.
    if (!usb3) xhci_delay_ms(20);
    *speed = spd;
    return true;
}

static bool enumerate_port(uint8_t port)
{
    uint32_t off = 0x400 + (uint32_t)(port - 1) * 0x10;
    xhci_port_diag_t *diag = &root_port_diag[port - 1];
    memset(diag, 0, sizeof(*diag));
    last_command_failed = false;
    enum_stage = "reset porta";
    uint32_t first = rd32(op, off);
    if (!(first & 1u)) {
        diag->failed = 1;
        diag->portsc = first;
        diag->stage = "nessun device connesso (CCS=0)";
        return false;
    }
    // Porta USB3 se lo dice il Supported Protocol Capability; se il
    // controller non lo pubblica, ci si fida della velocita' gia' visibile.
    bool usb3 = ((usb3_port_bitmap >> (port - 1)) & 1u) ||
                (((first >> 10) & 0xFu) >= 4u);
    // Come Linux: fino a 3 tentativi, un primo reset/indirizzo puo' fallire.
    for (unsigned int attempt = 0; attempt < 3; attempt++) {
        diag->attempts = (uint8_t)(attempt + 1);
        diag->speed = 0;
        last_command_failed = false;
        last_transfer_event_seen = false;
        last_transfer_event_type = last_transfer_event_slot = 0;
        last_transfer_completion = 0;
        last_transfer_residual = 0;
        if (attempt) xhci_delay_ms(100);
        enum_stage = "reset porta";
        if (!(rd32(op, off) & 1u)) {
            diag->failed = 1;
            diag->portsc = rd32(op, off);
            diag->stage = "device scollegato prima del reset";
            break;
        }
        uint8_t speed = 0;
        if (!root_port_reset(port, usb3, &speed)) {
            diag->failed = 1;
            diag->portsc = rd32(op, off);
            diag->stage = enum_stage;
        } else {
            diag->speed = speed;
            if (enumerate_device(port, speed, 0, 0, 0, 0, 0, 0)) {
                diag->failed = 0;
                diag->stage = "enumerazione riuscita";
                return true;
            }
            diag->failed = 1;
            diag->portsc = rd32(op, off);
            diag->stage = enum_stage;
        }
        diag->ep0_seen = last_transfer_event_seen;
        diag->ep0_type = last_transfer_event_type;
        diag->ep0_slot = last_transfer_event_slot;
        diag->ep0_completion = last_transfer_completion;
        diag->ep0_residual = last_transfer_residual;
        diag->command_failed = last_command_failed;
        diag->command_seen = last_command_event_seen;
        diag->command_type = last_command_type;
        diag->command_completion = last_command_completion;
        diag->command_slot = last_command_slot;
        diag->command_stage = last_command_stage;
    }
    return false;
}

static void queue_interrupt(xhci_device_t *dev)
{
    xhci_trb_t *ring = (xhci_trb_t *)dev->hid_ring;
    xhci_trb_t *t = &ring[dev->hid_prod];
    t->p0 = (uint32_t)(uintptr_t)dev->report;
    t->p1 = (uint32_t)((uintptr_t)dev->report >> 32);
    t->status = dev->report_size;
    // Ask xHCI to report short interrupt-IN packets as Transfer Events.
    // Real mice often return fewer bytes than wMaxPacketSize.
    t->control = (1u << 10) | (1u << 5) | (1u << 2) | dev->hid_cycle;
    __asm__ volatile("mfence" ::: "memory");
    dev->queued = 1;
    ring_doorbell(dev->slot, dev->dci);
}

// Gestisce un Transfer Event di un endpoint HID (report di tastiera/mouse).
// Puo' essere chiamata anche mentre si aspetta un comando: non manda comandi
// all'xHCI, al massimo segna l'endpoint come da riparare (hid_error).
static void hid_handle_transfer_event(const xhci_trb_t *ev)
{
    uint8_t slot = (uint8_t)(ev->control >> 24);
    uint8_t epid = (uint8_t)((ev->control >> 16) & 0x1Fu);
    for (unsigned int i = 0; i < device_count; i++) {
        xhci_device_t *dev = &devices[i];
        if (dev->slot != slot || !dev->configured || dev->dci != epid) continue;
        uint8_t completion = (uint8_t)(ev->status >> 24);
        uint32_t residual = ev->status & 0x00FFFFFFu;
        hid_transfer_event_count++;
        last_hid_completion = completion;
        if (completion == 1 || completion == 13) {
            dev->hid_fail = 0;
            if (completion == 13) hid_short_packet_count++;
            if (residual <= dev->report_size) {
                size_t actual = dev->report_size - residual;
                if (dev->protocol == 1) usb_hid_keyboard_report(dev->report, actual);
                else if (dev->protocol == 2) {
                    if (dev->abs_mouse)
                        usb_hid_mouse_absolute(dev->report, actual,
                            dev->ax_off, dev->ax_bits,
                            dev->ax_min, dev->ax_max,
                            dev->ay_off, dev->ay_bits,
                            dev->ay_min, dev->ay_max,
                            dev->btn_off, dev->btn_bits);
                    else usb_hid_mouse_report(dev->report, actual);
                }
                if (actual) hid_report_count++;
            }
            dev->hid_prod++;
            if (dev->hid_prod == XHCI_RING_SIZE - 1) {
                xhci_trb_t *ring = (xhci_trb_t *)dev->hid_ring;
                ring[dev->hid_prod].p0 = (uint32_t)(uintptr_t)ring;
                ring[dev->hid_prod].control = (6u << 10) | (1u << 1) | dev->hid_cycle;
                dev->hid_prod = 0; dev->hid_cycle ^= 1;
            }
            queue_interrupt(dev);
        } else if (completion == 26 || completion == 27) {
            // Stopped: lo abbiamo fermato noi, non e' un errore del device.
        } else {
            hid_transfer_error_count++;
            // Dopo 8 errori di fila senza un report buono ci arrendiamo
            // (device staccato o rotto), per non martellare il controller.
            if (dev->hid_fail < 8) {
                dev->hid_fail++;
                dev->hid_error = 1;
            }
        }
        return;
    }
}

// Un endpoint HID fermato da un errore (STALL, transaction error) non riparte
// da solo: Reset Endpoint + Set TR Dequeue Pointer, poi si rimette in coda.
static void hid_recover(xhci_device_t *dev)
{
    dev->hid_error = 0;
    ep_recover(dev->slot, dev->dci, (xhci_trb_t *)dev->hid_ring,
               dev->hid_prod, dev->hid_cycle);
    queue_interrupt(dev);
}

// Device staccato da una porta root: libera i suoi slot (anche quelli dei
// device dietro un hub) e toglie le voci dall'elenco. Senza questo, rimettendo
// il device lo slot riusato verrebbe confuso con la vecchia voce.
static void remove_devices_on_port(uint8_t port)
{
    for (unsigned int i = device_count; i > 0; i--) {
        xhci_device_t *dev = &devices[i - 1];
        if (dev->port != port) continue;
        disable_slot(dev);
        for (unsigned int j = i; j < device_count; j++)
            memcpy(&devices[j - 1], &devices[j], sizeof(devices[0]));
        device_count--;
    }
}

static bool xhci_init_controller(uint8_t bfound, uint8_t dfound,
                                uint8_t ffound, uint32_t bar)
{
    ready = false;
    active_pci_bus=bfound; active_pci_device=dfound; active_pci_function=ffound;
    enum_stage = "mappatura BAR xHCI";
    device_count = 0;
    hid_seen_n = 0;
    connected_port_count = failed_port_count = 0;
    hub_device_count = 0;
    root_connected_bitmap = root_powered_bitmap = 0;
    root_attempted_bitmap = 0;
    hid_protocol_fallback_count = 0;
    hid_report_count = hid_short_packet_count = 0;
    hid_transfer_event_count = hid_transfer_error_count = 0;
    last_hid_completion = 0;
    last_transfer_completion = 0;
    last_protocol_completion = 0;
    last_command_failed = false;
    last_command_event_seen = false;
    last_command_type = last_command_completion = last_command_slot = 0;
    last_command_stage = "nessuno";
    last_failed_port = 0;
    last_failed_stage = "nessuna";
    memset(root_port_diag, 0, sizeof(root_port_diag));
    mmio=op=runtime=doorbells=NULL;
    cmd_ring=event_ring=NULL; erst=NULL; dcbaa=NULL;
    scratchpads=NULL; scratchpad_count=0;
    memset(input_context,0,sizeof(input_context));
    memset(output_context,0,sizeof(output_context));
    memset(devices,0,sizeof(devices));
    uint64_t base=bar&0xFFFFFFF0u;
    if (((bar>>1)&3)==2) base |= (uint64_t)pci_read(bfound,dfound,ffound,0x14)<<32;
    if (!base) return false;
    // Su PC reali il BAR xHCI sta spesso sopra i 4GB: va mappato prima di
    // toccarlo, altrimenti page fault (sotto i 4GB e' gia' mappato dal boot).
    // I buffer DMA restano comunque sotto i 4GB (controllo in dma_alloc).
    if (!paging_is_low(base, 4u * 1024u * 1024u))
        paging_map_range(base, 4u * 1024u * 1024u);
    pci_enable_dma(bfound,dfound,ffound);
    mmio=(volatile uint8_t *)(uintptr_t)base;
    caplen=mmio[0];
    uint32_t hcs=rd32(mmio,4), hcs2=rd32(mmio,8), hcc=rd32(mmio,0x10);
    max_slots=hcs&0xFF; max_ports=(hcs>>24)&0xFF;
    if (!max_slots || !max_ports) { enum_stage = "parametri xHCI nulli"; return false; }
    if (max_slots>XHCI_MAX_SLOTS) max_slots=XHCI_MAX_SLOTS;
    if (max_ports>XHCI_MAX_PORTS) max_ports=XHCI_MAX_PORTS;
    scratchpad_count=(((hcs2>>21)&0x1Fu)<<5)|((hcs2>>27)&0x1Fu);
    context_size=(hcc&(1u<<2))?64:32;
    port_power_control=(hcc&(1u<<3))!=0;
    op=mmio+caplen;
    doorbells=mmio+(rd32(mmio,0x14)&~3u);
    runtime=mmio+(rd32(mmio,0x18)&~0x1Fu);

    // Quali porte root sono USB 3 (SuperSpeed) e quali USB 2: lo dicono i
    // "Supported Protocol" nelle extended capabilities (ID 2). Serve per
    // scegliere il tipo di reset giusto per ogni porta.
    usb3_port_bitmap=0;
    {
        uint32_t x=(hcc>>16)*4;
        for (unsigned int hops=0;x && hops<64;hops++) {
            uint32_t cap=rd32(mmio,x);
            if ((cap&0xFF)==2 && ((cap>>24)&0xFF)==3) {
                uint32_t pw=rd32(mmio,x+8);
                uint32_t first=pw&0xFF, count=(pw>>8)&0xFF;
                for (uint32_t i=0;i<count;i++) {
                    uint32_t pn=first+i; // numerazione da 1
                    if (pn>=1 && pn<=XHCI_MAX_PORTS)
                        usb3_port_bitmap|=1u<<(pn-1);
                }
            }
            uint32_t nx=(cap>>8)&0xFFu;
            if (!nx) break;
            x+=nx*4;
        }
    }

    // BIOS/OS ownership hand-off through xHCI legacy support capability.
    uint32_t ext=(hcc>>16)*4;
    for (unsigned int hops=0;ext && hops<64;hops++) {
        uint32_t cap=rd32(mmio,ext);
        if ((cap&0xFF)==1) {
            // OS Owned è nel byte alto; scriverlo byte-per-byte evita di
            // sovrascrivere il semaforo BIOS Owned, aggiornato dal firmware.
            mmio[ext + 3] = (uint8_t)(mmio[ext + 3] | 1u);
            // Il firmware può impiegare fino a un secondo a cedere l'HC.
            // Non inizializzare/reset-tare xHCI mentre BIOS Owned è ancora 1.
            bool bios_released = false;
            for (unsigned int ms = 0; ms < 1000; ++ms) {
                if (!(rd32(mmio,ext) & (1u << 16))) {
                    bios_released = true;
                    break;
                }
                xhci_delay_ms(1);
            }
            if (!bios_released) {
                enum_stage = "timeout handoff BIOS xHCI";
                return false;
            }
            // USBLEGCTLSTS: zero disabilita gli SMI USB lasciati dal BIOS;
            // gli status W1C restano intatti perché qui scriviamo solo zeri.
            wr32(mmio,ext + 4,0);
            break;
        }
        uint32_t next = (cap >> 8) & 0xFFu;
        if (!next) break;
        ext += next * 4;
    }

    enum_stage = "arresto xHCI";
    wr32(op,0,(rd32(op,0)&~1u));
    for(volatile uint32_t n=0;n<2000000;n++) if(rd32(op,4)&1) break;
    if (!(rd32(op,4)&1)) { enum_stage = "timeout arresto xHCI"; return false; }
    enum_stage = "reset xHCI";
    wr32(op,0,rd32(op,0)|(1u<<1));
    bool reset_done=false;
    for(volatile uint32_t n=0;n<4000000;n++)
        if(!(rd32(op,0)&(1u<<1)) && !(rd32(op,4)&(1u<<11))) { reset_done=true; break; }
    if (!reset_done) { enum_stage = "timeout reset xHCI"; return false; }
    if (!(rd32(op,8)&1u)) { enum_stage = "pagine DMA 4K non supportate"; return false; }

    enum_stage = "allocazione strutture DMA";
    cmd_ring=dma_alloc(sizeof(xhci_trb_t)*XHCI_RING_SIZE,XHCI_RING_ALIGNMENT);
    event_ring=dma_alloc(sizeof(xhci_trb_t)*XHCI_EVENT_SIZE,XHCI_RING_ALIGNMENT);
    erst=dma_alloc(sizeof(xhci_erst_t),64);
    dcbaa=dma_alloc(sizeof(uint64_t)*256,64);
    if(!cmd_ring||!event_ring||!erst||!dcbaa) return false;
    // Allocate DCBAA, device contexts, and required xHCI scratchpad pages
    // before handing the DMA structures to the running controller.
    for(unsigned int s=1;s<=max_slots;s++) {
        input_context[s-1]=dma_alloc_b(XHCI_CTX_MAX*33,64,4096);
        output_context[s-1]=dma_alloc_b(XHCI_CTX_MAX*32,64,4096);
        if(!input_context[s-1]||!output_context[s-1]) return false;
        dcbaa[s]=(uint64_t)(uintptr_t)output_context[s-1];
    }
    if(scratchpad_count) {
        scratchpads=dma_alloc(sizeof(uint64_t)*scratchpad_count,64);
        if(!scratchpads) return false;
        for(unsigned int i=0;i<scratchpad_count;i++) {
            void *page=dma_alloc(4096,4096);
            if(!page) return false;
            scratchpads[i]=(uint64_t)(uintptr_t)page;
        }
        dcbaa[0]=(uint64_t)(uintptr_t)scratchpads;
    }
    enum_stage = "configurazione ring xHCI";
    command_index=event_index=0; command_cycle=event_cycle=1;
    cmd_ring[XHCI_RING_SIZE-1].p0=(uint32_t)(uintptr_t)cmd_ring;
    cmd_ring[XHCI_RING_SIZE-1].control=(6u<<10)|(1u<<1)|1u;
    erst->address=(uint64_t)(uintptr_t)event_ring; erst->size=XHCI_EVENT_SIZE;
    wr64(op,0x30,(uint64_t)(uintptr_t)dcbaa);
    wr64(op,0x18,(uint64_t)(uintptr_t)cmd_ring|1u);
    // Ordine come da specifica: ERSTSZ, poi ERDP, per ultimo ERSTBA (che
    // avvia l'event ring).
    wr32(runtime,0x28,1);
    wr64(runtime,0x38,(uint64_t)(uintptr_t)event_ring);
    wr64(runtime,0x30,(uint64_t)(uintptr_t)erst);
    wr32(runtime,0x20,2); // Enable interrupter; polling consumes its event ring.
    wr32(op,0x38,max_slots);
    enum_stage = "avvio controller xHCI";
    wr32(op,0,rd32(op,0)|1u);
    for(volatile uint32_t n=0;n<2000000;n++) if(!(rd32(op,4)&1)) break;
    if(rd32(op,4)&1) { enum_stage = "timeout avvio xHCI"; return false; }
    ready=true;
    (void)xhci_power_root_ports(op, max_ports, port_power_control);
    // Anche con PP gia' impostato dal firmware, attendi il power-good e il
    // debounce USB prima di leggere CCS: su portatili reali il link sale dopo.
    xhci_delay_ms(100);
    // Su alcuni controller (es. qemu-xhci) il bit CCS puo' salire leggermente
    // piu' tardi: se nessuna porta e' ancora connessa, attendi fino a 500 ms.
    // Su hardware reale/VirtualBox dove le porte sono gia' pronte, esce subito.
    for (int wait_step = 0; wait_step < 10; ++wait_step) {
        bool any_connected = false;
        for (uint8_t port = 1; port <= max_ports; ++port) {
            if (rd32(op, 0x400 + (uint32_t)(port - 1) * 0x10) & 1u) {
                any_connected = true;
                break;
            }
        }
        if (any_connected) break;
        xhci_delay_ms(50);
    }
    for (uint8_t port = 1; port <= max_ports; ++port) {
        uint32_t portsc = rd32(op, 0x400 + (uint32_t)(port - 1) * 0x10);
        if (portsc & (1u << 9)) root_powered_bitmap |= 1u << (port - 1);
        if (portsc & 1u) root_connected_bitmap |= 1u << (port - 1);
    }
    for(uint8_t port=1;port<=max_ports;port++) {
        uint32_t portsc = rd32(op, 0x400 + (uint32_t)(port - 1) * 0x10);
        if (!(portsc & 1)) continue;
        root_attempted_bitmap |= 1u << (port - 1);
        connected_port_count++;
        if (!enumerate_port(port)) {
            failed_port_count++;
            last_failed_port = port;
            last_failed_stage = enum_stage;
        }
    }
    for(unsigned int i=0;i<device_count;i++) if(devices[i].configured) queue_interrupt(&devices[i]);
    return true;
}

bool xhci_init(void)
{
    typedef struct {
        uint8_t bus, device, function;
        uint32_t bar, ports;
        unsigned int connected;
    } candidate_t;
    candidate_t candidates[XHCI_MAX_CONTROLLERS];
    unsigned int candidates_n=0;
    candidate_diag_count=0;
    xhci_state_count=0;
    ready=false;
    enum_stage="scansione controller PCI";

    for (unsigned int b=0;b<256;b++)
    for (unsigned int d=0;d<32;d++)
    for (unsigned int f=0;f<8;f++) {
        uint32_t id=pci_read((uint8_t)b,(uint8_t)d,(uint8_t)f,0);
        if ((uint16_t)id==0xFFFF) { if(!f) break; else continue; }
        uint32_t cc=pci_read((uint8_t)b,(uint8_t)d,(uint8_t)f,8);
        if ((cc>>24)!=0x0C || ((cc>>16)&0xFF)!=3 ||
            ((cc>>8)&0xFF)!=0x30 || candidates_n>=XHCI_MAX_CONTROLLERS)
            continue;
        uint32_t bar=pci_read((uint8_t)b,(uint8_t)d,(uint8_t)f,0x10);
        if (bar & 1u) continue;
        uint64_t base=bar&0xFFFFFFF0u;
        if (((bar>>1)&3u)==2u)
            base|=(uint64_t)pci_read((uint8_t)b,(uint8_t)d,(uint8_t)f,0x14)<<32;
        if (!base) continue;
        candidate_t *c=&candidates[candidates_n++];
        c->bus=(uint8_t)b; c->device=(uint8_t)d; c->function=(uint8_t)f;
        c->bar=bar;
        c->connected=xhci_connected_ports(c->bus,c->device,c->function,
                                          bar,&c->ports);
    }

    // Ordina per dispositivi collegati, poi porte root: inizializza prima il
    // controller più probabile, ma alla fine prova comunque tutti gli xHCI.
    for (unsigned int i=0;i<candidates_n;i++)
    for (unsigned int j=i+1;j<candidates_n;j++)
        if (candidates[j].connected>candidates[i].connected ||
            (candidates[j].connected==candidates[i].connected &&
             candidates[j].ports>candidates[i].ports)) {
            candidate_t tmp=candidates[i]; candidates[i]=candidates[j];
            candidates[j]=tmp;
        }

    bool have_failure=false;
    for (unsigned int i=0;i<candidates_n;i++) {
        bool ok=xhci_init_controller(candidates[i].bus,candidates[i].device,
                                     candidates[i].function,candidates[i].bar);
        if (candidate_diag_count < XHCI_MAX_CONTROLLERS) {
            xhci_candidate_diag_t *diag = &candidate_diag[candidate_diag_count++];
            diag->bus = candidates[i].bus;
            diag->device = candidates[i].device;
            diag->function = candidates[i].function;
            diag->started = ok ? 1 : 0;
            diag->stage = enum_stage;
        }
        if (ok) {
            if (xhci_state_count<XHCI_MAX_CONTROLLERS)
                xhci_state_save(&xhci_states[xhci_state_count++]);
        } else if (!xhci_state_count && !have_failure) {
            xhci_state_save(&xhci_states[0]);
            have_failure=true;
        }
    }
    if (!xhci_state_count && have_failure) xhci_state_count=1;
    if (xhci_state_count) xhci_state_load(&xhci_states[0]);
    else { ready=false; enum_stage="nessun controller xHCI PCI valido"; }
    return xhci_state_count != 0 && ready;
}

static void xhci_poll_current(void)
{
    if(!ready) return;
    for(unsigned int guard=0;guard<XHCI_EVENT_SIZE;guard++) {
        volatile uint32_t *e=(volatile uint32_t *)&event_ring[event_index];
        if((e[3]&1)!=event_cycle) break;
        xhci_trb_t copy=event_snapshot(); event_advance();
        if(((copy.control>>10)&0x3F)==32) hid_handle_transfer_event(&copy);
    }
    // Endpoint HID fermati da un errore: riparali (vedi hid_recover).
    for(unsigned int i=0;i<device_count;i++)
        if(devices[i].configured && devices[i].hid_error)
            hid_recover(&devices[i]);
    // xHCI può notificare la connessione dopo la scansione iniziale (power
    // good/debounce o hotplug). Rileva CCS anche quando l'evento 34 era già
    // stato consumato da una transazione di controllo.
    for (uint32_t port = 1; port <= max_ports; ++port) {
        uint32_t bit = 1u << (port - 1);
        uint32_t portsc = rd32(op, 0x400 + (port - 1) * 0x10);
        if (!(portsc & 1u)) {
            // Device staccato: libera i suoi slot e permetti un nuovo ingresso.
            if (root_attempted_bitmap & bit)
                remove_devices_on_port((uint8_t)port);
            root_attempted_bitmap &= ~bit;
            continue;
        }
        if (root_attempted_bitmap & bit) continue;
        root_attempted_bitmap |= bit;
        connected_port_count++;
        xhci_delay_ms(100); // debounce USB: il device deve restare stabile
        if (!enumerate_port((uint8_t)port)) {
            failed_port_count++;
            last_failed_port = (uint8_t)port;
            last_failed_stage = enum_stage;
        }
        // Un device collegato a caldo va messo in ascolto dei suoi report.
        for (unsigned int i = 0; i < device_count; i++)
            if (devices[i].configured && !devices[i].queued)
                queue_interrupt(&devices[i]);
    }
}

void xhci_poll(void)
{
    if (!xhci_state_count) {
        xhci_poll_current();
        return;
    }
    for (unsigned int i=0;i<xhci_state_count;i++) {
        if (!xhci_states[i].ready) continue;
        xhci_state_load(&xhci_states[i]);
        xhci_poll_current();
        xhci_state_save(&xhci_states[i]);
    }
    xhci_state_load(&xhci_states[0]);
}

bool xhci_ready(void)
{
    if (!xhci_state_count) return ready;
    for (unsigned int i=0;i<xhci_state_count;i++)
        if (xhci_states[i].ready) return true;
    return false;
}

static void xhci_print_num(unsigned int value)
{
    char digits[10]; unsigned int count=0;
    if (!value) { print_char('0'); return; }
    while(value && count<sizeof(digits)) { digits[count++]=(char)('0'+value%10); value/=10; }
    while(count) print_char(digits[--count]);
}

static void xhci_print_signed(int value)
{
    if (value < 0) {
        print_char('-');
        xhci_print_num((unsigned int)(-value));
    } else {
        xhci_print_num((unsigned int)value);
    }
}

static void xhci_print_hex(uint16_t value)
{
    static const char hex[]="0123456789ABCDEF";
    for(int shift=12;shift>=0;shift-=4) print_char(hex[(value>>shift)&15]);
}

static void xhci_print_hex32(uint32_t value)
{
    print_str("0x");
    xhci_print_hex((uint16_t)(value >> 16));
    xhci_print_hex((uint16_t)value);
}

static void xhci_print_devices_current(void)
{
    if (!ready) {
        print_str("xHCI non avviato; fase: "); print_str(enum_stage);
        print_str("; controller PCI "); xhci_print_num(active_pci_bus);
        print_char(':'); xhci_print_num(active_pci_device); print_char('.');
        xhci_print_num(active_pci_function); print_char('\n');
        return;
    }
    unsigned int keyboards=0, mice=0;
    for(unsigned int i=0;i<device_count;i++) if(devices[i].configured) {
        if(devices[i].protocol==1) keyboards++;
        else if(devices[i].protocol==2) mice++;
    }
    print_str("HID USB rilevati: tastiere="); xhci_print_num(keyboards);
    print_str(" mouse="); xhci_print_num(mice); print_char('\n');
    print_str("Report HID ricevuti="); xhci_print_num(hid_report_count);
    print_str(" pacchetti corti="); xhci_print_num(hid_short_packet_count);
    print_str(" eventi="); xhci_print_num(hid_transfer_event_count);
    print_str(" errori="); xhci_print_num(hid_transfer_error_count);
    print_str(" ultimo completion="); xhci_print_num(last_hid_completion);
    print_char('\n');
    int32_t mouse_x, mouse_y;
    int8_t mouse_dx, mouse_dy;
    uint32_t moving_reports;
    mouse_get_debug_state(&mouse_x, &mouse_y, &mouse_dx, &mouse_dy,
                          &moving_reports);
    print_str("Mouse USB: posizione="); xhci_print_signed(mouse_x);
    print_char(','); xhci_print_signed(mouse_y);
    print_str(" ultimo movimento="); xhci_print_signed(mouse_dx);
    print_char(','); xhci_print_signed(mouse_dy);
    print_str(" report con movimento="); xhci_print_num(moving_reports);
    print_char('\n');
    print_str("Controller xHCI scelto=PCI "); xhci_print_num(active_pci_bus);
    print_char(':'); xhci_print_num(active_pci_device); print_char('.');
    xhci_print_num(active_pci_function); print_char('\n');
    print_str("Registri xHCI: USBCMD=");
    xhci_print_hex32(rd32(op, 0));
    print_str(" USBSTS="); xhci_print_hex32(rd32(op, 4));
    print_str(" PAGESIZE="); xhci_print_hex32(rd32(op, 8));
    print_char('\n');
    print_str("Hub USB enumerati="); xhci_print_num(hub_device_count);
    print_char('\n');
    uint32_t live_connected = 0, live_powered = 0;
    unsigned int live_count = 0;
    for (uint32_t port = 1; port <= max_ports; ++port) {
        uint32_t portsc = rd32(op, 0x400 + (port - 1) * 0x10);
        if (portsc & 1u) { live_connected |= 1u << (port - 1); live_count++; }
        if (portsc & (1u << 9)) live_powered |= 1u << (port - 1);
    }
    print_str("Porte root xHCI: collegate=0x");
    xhci_print_hex((uint16_t)(live_connected >> 16));
    xhci_print_hex((uint16_t)live_connected);
    print_str(" alimentate=0x");
    xhci_print_hex((uint16_t)(live_powered >> 16));
    xhci_print_hex((uint16_t)live_powered);
    print_char('\n');
    print_str("Porte connesse="); xhci_print_num(live_count);
    print_str(" enumerazioni fallite="); xhci_print_num(failed_port_count);
    print_str(" fallback SET_PROTOCOL="); xhci_print_num(hid_protocol_fallback_count);
    if (hid_protocol_fallback_count) {
        print_str(" completion code="); xhci_print_num(last_protocol_completion);
    }
    if (failed_port_count) {
        print_str(" ultima=porta "); xhci_print_num(last_failed_port);
        print_str(" fase "); print_str(last_failed_stage);
    }
    print_char('\n');
    if (failed_port_count) {
        // Riga separata e corta: la diagnostica precedente veniva tagliata
        // sullo schermo proprio dopo il nome della fase, nascondendo il dato
        // decisivo per distinguere timeout, STALL e Transaction Error.
        print_str("Ultimo EP0: evento=");
        xhci_print_num(last_transfer_event_seen ? 1u : 0u);
        print_str(" tipo="); xhci_print_num(last_transfer_event_type);
        print_str(" slot="); xhci_print_num(last_transfer_event_slot);
        print_str(" completion="); xhci_print_num(last_transfer_completion);
        print_str(" residuo="); xhci_print_num(last_transfer_residual);
        print_char('\n');
    }
    print_str("PORTSC grezzi:");
    for (uint32_t port = 1; port <= max_ports; ++port) {
        print_char(' '); xhci_print_num(port); print_str("=0x");
        uint32_t portsc = rd32(op, 0x400 + (port - 1) * 0x10);
        xhci_print_hex((uint16_t)(portsc >> 16));
        xhci_print_hex((uint16_t)portsc);
        if ((port % 4u) == 0 && port < max_ports)
            print_str("\n  ");
    }
    print_char('\n');
    print_str("Velocita' xHCI: 1=Full 2=Low 3=High 4=Super 5=SuperPlus\n");
    print_str("Completion: 0=nessun evento/timeout 1=OK 4=errore transazione 6=STALL\n");
    for (uint32_t port = 1; port <= max_ports; ++port) {
        const xhci_port_diag_t *d = &root_port_diag[port - 1];
        if (!d->failed) continue;
        print_str("USB debug porta "); xhci_print_num(port);
        print_str(": tentativo="); xhci_print_num(d->attempts);
        print_str(" speed="); xhci_print_num(d->speed);
        print_str(" PORTSC="); xhci_print_hex32(d->portsc);
        print_str(" fase="); print_str(d->stage ? d->stage : "sconosciuta");
        print_char('\n');
        print_str("  EP0 evento="); xhci_print_num(d->ep0_seen);
        print_str(" tipo="); xhci_print_num(d->ep0_type);
        print_str(" slot="); xhci_print_num(d->ep0_slot);
        print_str(" completion="); xhci_print_num(d->ep0_completion);
        print_str(" residuo="); xhci_print_num(d->ep0_residual);
        print_char('\n');
        if (d->command_failed) {
            print_str("  Comando xHCI fallito: tipo=");
            xhci_print_num(d->command_type);
            print_str(" evento="); xhci_print_num(d->command_seen);
            print_str(" slot="); xhci_print_num(d->command_slot);
            print_str(" completion="); xhci_print_num(d->command_completion);
            print_str(" fase=");
            print_str(d->command_stage ? d->command_stage : "sconosciuta");
            print_char('\n');
        }
    }
    for(unsigned int i=0;i<device_count;i++) if(devices[i].configured) {
        xhci_device_t *d=&devices[i];
        print_str("  "); print_str(d->protocol==1?"tastiera":"mouse");
        print_str(" su porta "); xhci_print_num(d->port);
        print_str(" VID="); xhci_print_hex(d->vendor);
        print_str(" PID="); xhci_print_hex(d->product); print_char('\n');
    }
}

void xhci_print_devices(void)
{
    print_str("Probe controller xHCI: ");
    xhci_print_num(candidate_diag_count);
    print_char('\n');
    for (unsigned int i = 0; i < candidate_diag_count; ++i) {
        const xhci_candidate_diag_t *d = &candidate_diag[i];
        print_str("  PCI "); xhci_print_num(d->bus); print_char(':');
        xhci_print_num(d->device); print_char('.'); xhci_print_num(d->function);
        print_str(" avvio="); print_str(d->started ? "si" : "no");
        print_str(" fase="); print_str(d->stage ? d->stage : "sconosciuta");
        print_char('\n');
    }
    if (!xhci_state_count) {
        xhci_print_devices_current();
        return;
    }
    for (unsigned int i=0;i<xhci_state_count;i++) {
        xhci_state_load(&xhci_states[i]);
        xhci_print_devices_current();
    }
    xhci_state_load(&xhci_states[0]);
}
