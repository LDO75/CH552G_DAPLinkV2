#include "Uart.h"
#include "Debug.H"

#pragma NOAREGS

#define UART_QUEUE_SIZE 128
#define UART_QUEUE_MASK (UART_QUEUE_SIZE - 1)
#define UART_TIMER_HZ (FREQ_SYS / 16UL)
#define UART_MIN_BAUD 50UL
#define UART_MAX_BAUD 115200UL
#define UART_DEFAULT_BAUD UART_MAX_BAUD
#define UART_DEFAULT_RELOAD (0U - (UINT16)((UART_TIMER_HZ + UART_DEFAULT_BAUD / 2) / UART_DEFAULT_BAUD))

#define UART_8N1 0
#define UART_8O1 1
#define UART_8E1 2
#define UART_8N2 3

// USB DMA occupies 0x0000-0x02FF on the CH552.
static UINT8X tx_queue[UART_QUEUE_SIZE] _at_ 0x0300;
static UINT8X rx_queue[UART_QUEUE_SIZE] _at_ 0x0380;
static UINT8 tx_read, tx_write, rx_read, rx_write;
static UINT8 line_mode;
static UINT16 pending_reload;
static UINT8 pending_mode, pending_stop_ms;
static UINT8 stop_guard_ms = 2;
static UINT8 stop_time_left;
static const UINT8C odd_parity[16] = {
    0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0
};
#define UART_PARITY(value) (odd_parity[((value) ^ ((value) >> 4)) & 0x0F])
static BOOL tx_busy, usb_in_busy, usb_in_needs_short;

#define UART_LOAD_TX() do {                                       \
    UINT8 next_byte = tx_queue[tx_read];                          \
    tx_read = (tx_read + 1U) & UART_QUEUE_MASK;                    \
    if (line_mode != UART_8N1) {                                  \
        TB8 = (line_mode == UART_8N2) ||                           \
              (UART_PARITY(next_byte) ^ (line_mode == UART_8O1)); \
    }                                                             \
    SBUF = next_byte;                                             \
} while (0)

#define UART_TX_SPACE() ((tx_read - tx_write - 1U) & UART_QUEUE_MASK)

void UART_Init(void)
{
    P3_MOD_OC |= 0x03;
    P3_DIR_PU |= 0x03;
    T2CON = 0;
    T2MOD = (T2MOD & ~T2OE) | bTMR_CLK | bT2_CLK;
    RCAP2 = UART_DEFAULT_RELOAD;
    TL2 = RCAP2L;
    TH2 = RCAP2H;
    SCON = 0x50;
    TCLK = 1;
    RCLK = 1;
    TR2 = 1;
    ES = 1;
}

BOOL UART_RequestLineCoding(const UINT8X *coding)
{
    UINT32 baud = (UINT32)coding[0] | ((UINT32)coding[1] << 8)
                | ((UINT32)coding[2] << 16) | ((UINT32)coding[3] << 24);
    UINT8 mode;

    if (coding[6] != 8 || coding[4] == 1 || coding[4] > 2 || coding[5] > 2)
        return FALSE;

    mode = coding[5];
    if (coding[4] == 2)
    {
        if (mode != UART_8N1)
            return FALSE;
        mode = UART_8N2;
    }

    if (baud < UART_MIN_BAUD || baud > UART_MAX_BAUD)
        return FALSE;

    // Round to the nearest Timer 2 reload count for the requested nominal rate.
    pending_reload = 0U - (UINT16)((UART_TIMER_HZ + baud / 2U) / baud);
    pending_mode = mode;
    // TI can precede the end of the stop bit. Allow for both stops and tick phase.
    pending_stop_ms = (UINT8)(((mode == UART_8N2 ? 2000UL : 1000UL) + baud - 1UL)
                            / baud + 1UL);
    return TRUE;
}

BOOL UART_ApplyLineCoding(void)
{
    if (line_mode == pending_mode && RCAP2 == pending_reload)
        return TRUE;
    if (tx_busy || stop_time_left)
        return FALSE;

    TR2 = 0;
    SCON = (pending_mode == UART_8N1) ? 0x50 : 0xD0;
    line_mode = pending_mode;
    stop_guard_ms = pending_stop_ms;
    RCAP2 = pending_reload;
    TL2 = RCAP2L;
    TH2 = RCAP2H;
    TR2 = 1;
    return TRUE;
}

void UART_Reset_USB(void)
{
    tx_write = tx_read;
    rx_read = rx_write;
    usb_in_busy = FALSE;
    usb_in_needs_short = FALSE;
}

void UART_Get_USB_Data(UINT8 count)
{
    UINT8 index;

    for (index = 0; index < count; index++)
    {
        tx_queue[tx_write] = Ep1BufferO[index];
        tx_write = (tx_write + 1U) & UART_QUEUE_MASK;
    }

    if (count && !tx_busy)
    {
        tx_busy = TRUE;
        UART_LOAD_TX();
    }

    if (UART_TX_SPACE() < CDC_PACKET_SIZE)
        UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
}

void UART_USB_In_Complete(void)
{
    usb_in_busy = FALSE;
}

// Call from the CDC timer, with USB and UART interrupts at the same priority.
void UART_Send_USB_Data(BOOL allow_out)
{
    UINT8 count, index;

    if (stop_time_left)
        stop_time_left--;
    if (allow_out && UART_TX_SPACE() >= CDC_PACKET_SIZE &&
        (UEP1_CTRL & MASK_UEP_R_RES) == UEP_R_RES_NAK)
        UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
    if (usb_in_busy || (UEP1_CTRL & MASK_UEP_T_RES) == UEP_T_RES_STALL)
        return;

    count = (rx_write - rx_read) & UART_QUEUE_MASK;
    if (count < CDC_PACKET_SIZE)
    {
        if (!count && !usb_in_needs_short)
            return;
    }
    else
    {
        count = CDC_PACKET_SIZE;
    }

    for (index = 0; index < count; index++)
    {
        Ep1BufferI[index] = rx_queue[rx_read];
        rx_read = (rx_read + 1U) & UART_QUEUE_MASK;
    }

    UEP1_T_LEN = count;
    usb_in_needs_short = (count == CDC_PACKET_SIZE);
    usb_in_busy = TRUE;
    UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_ACK;
}

void Uart0_ISR(void) interrupt INT_NO_UART0 using 1
{
    UINT8 value, next;
    BOOL ninth_bit;

    if (RI)
    {
        ninth_bit = RB8;
        value = SBUF;
        RI = 0;
        next = (rx_write + 1U) & UART_QUEUE_MASK;
        if (next != rx_read &&
            ((line_mode == UART_8N1 || line_mode == UART_8N2)
                ? ninth_bit : (ninth_bit == (UART_PARITY(value) ^ (line_mode == UART_8O1)))))
        {
            rx_queue[rx_write] = value;
            rx_write = next;
        }
    }

    if (TI)
    {
        TI = 0;
        if (tx_read != tx_write)
            UART_LOAD_TX();
        else
        {
            tx_busy = FALSE;
            stop_time_left = stop_guard_ms;
        }
    }
}
