/*
 * Copyright (c) 2013-2017 ARM Limited. All rights reserved.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed under the Apache License, Version 2.0 (the License); you may
 * not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an AS IS BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * ----------------------------------------------------------------------
 *
 * $Date:        1. December 2017
 * $Revision:    V2.0.0
 *
 * Project:      CMSIS-DAP Source
 * Title:        SW_DP.c CMSIS-DAP SW DP I/O
 *
 *---------------------------------------------------------------------------*/

#include "DAP.h"
#include "Debug.H"

#define SWDIO_MASK (1U << 5)
#define SWDIO_INPUT() do { SWD = 1; P1_DIR_PU &= ~SWDIO_MASK; } while (0)
#define SWDIO_OUTPUT() do { SWD = 1; P1_DIR_PU |= SWDIO_MASK; } while (0)

// Each iteration includes a NOP and loop control. Interrupts can extend a pulse.
static UINT8 swd_half_cycles = FREQ_SYS / 6000000UL;
static UINT16 swd_slow_half_cycles;
// DP SELECT is write-only. Keep the last successful selection for probe-local reset.
static UINT8I swd_select[4];

static void SWD_HalfCycle(void)
{
    UINT8 cycles = swd_half_cycles;

    if (cycles)
    {
        do { _nop_(); } while (--cycles);
    }
    else if (swd_slow_half_cycles)
    {
        UINT16 slow_cycles = swd_slow_half_cycles;
        WDOG_COUNT = 0; // Very slow SWD clocks can span a watchdog period.
        do { _nop_(); } while (--slow_cycles);
    }
}

BOOL SWD_SetClock(UINT32 frequency)
{
    UINT32 cycles;

    if (frequency == 0)
        return FALSE;
    if (frequency >= FREQ_SYS / 6UL)
    {
        swd_half_cycles = 0;
        swd_slow_half_cycles = 0;
        return TRUE;
    }

    cycles = (FREQ_SYS / 6UL + frequency - 1UL) / frequency;
    if (cycles > 65535UL)
        return FALSE;
    if (cycles > 255UL)
    {
        swd_half_cycles = 0;
        swd_slow_half_cycles = (UINT16)cycles;
    }
    else
    {
        swd_half_cycles = (UINT8)cycles;
        swd_slow_half_cycles = 0;
    }
    return TRUE;
}

#define SW_CLOCK_CYCLE() do { SWK = 0; SWD_HalfCycle(); SWK = 1; SWD_HalfCycle(); } while (0)
#define SW_WRITE_BIT(bits) do { SWK = 0; SWD = (bits) & 1; SWD_HalfCycle(); SWK = 1; SWD_HalfCycle(); } while (0)
#define SW_READ_BIT(bits) do { SWK = 0; SWD_HalfCycle(); bits = SWD; SWK = 1; SWD_HalfCycle(); } while (0)

/** Setup SWD I/O pins: SWCLK, SWDIO, and nRESET.
Configures the DAP Hardware I/O pins for Serial Wire Debug (SWD) mode:
 - SWCLK, SWDIO, nRESET to output mode and set to default high level.
 - TDI, TMS, nTRST to HighZ mode (pins are unused in SWD mode).
*/
void PORT_SWD_SETUP(void)
{
    // Set SWCLK HIGH
    //推挽输出
    P1_MOD_OC = P1_MOD_OC & ~(1 << 7);
    P1_DIR_PU = P1_DIR_PU | (1 << 7);
    SWK = 1;
    // Set SWDIO HIGH
    //推挽输出
    P1_MOD_OC = P1_MOD_OC & ~(1 << 5);
    P1_DIR_PU = P1_DIR_PU | (1 << 5);
    SWD = 1;
		//Input
    P1_MOD_OC = P1_MOD_OC & ~(1 << 6);
    P1_DIR_PU = P1_DIR_PU & ~(1 << 6);
    // Set RESET HIGH
	
    //推挽输出
    RST = 0;
}

void PORT_SWD_OFF(void)
{
		//Input
    RST = 0;
    P1_MOD_OC = P1_MOD_OC & ~(1 << 5);
    P1_DIR_PU = P1_DIR_PU & ~(1 << 5);
    P1_MOD_OC = P1_MOD_OC & ~(1 << 7);
    P1_DIR_PU = P1_DIR_PU & ~(1 << 7);
}

// Retry only WAIT. A fault means the target did not accept the transaction.
static BOOL SWD_ResetTransfer(UINT8 request, UINT8I *value)
{
    UINT8 attempts = 8;
    UINT8 status;

    do
    {
        if (DAP_Reset_Pending)
            return FALSE;
        status = SWD_Transfer(request, value);
        if (status != DAP_TRANSFER_WAIT)
            return status == DAP_TRANSFER_OK;
    } while (--attempts);
    return FALSE;
}

#define MEM_AP_CSW (DAP_TRANSFER_APnDP)
#define MEM_AP_TAR (DAP_TRANSFER_APnDP | DAP_TRANSFER_A2)
#define MEM_AP_DRW (DAP_TRANSFER_APnDP | DAP_TRANSFER_A2 | DAP_TRANSFER_A3)

static BOOL SWD_ResetReadAP(UINT8 reg, UINT8I *value)
{
    return SWD_ResetTransfer(reg | DAP_TRANSFER_RnW, NULL) &&
           SWD_ResetTransfer(DP_RDBUFF | DAP_TRANSFER_RnW, value);
}

BOOL SWD_ResetTarget_Soft(void)
{
    UINT8I value[4];
    UINT8I previous_select[4];
    UINT8I previous_csw[4];
    UINT8I previous_tar[4];
    UINT8 attempts;
    BOOL completed = FALSE;

    memcpy(previous_select, swd_select, sizeof(previous_select));
    value[0] = 0x1E;
    value[1] = value[2] = value[3] = 0;
    if (!SWD_ResetTransfer(DP_ABORT, value))
        return FALSE;

    value[0] = 0;
    if (!SWD_ResetTransfer(DP_SELECT, value))
        return FALSE;

    if (!SWD_ResetTransfer(DP_CTRL_STAT | DAP_TRANSFER_RnW, value))
        goto restore_select;
    if ((value[3] & 0xA0) != 0xA0)
    {
        // The host may have powered down debug before asking for Reset & Run.
        value[0] = value[1] = value[2] = 0;
        value[3] = 0x50;
        if (!SWD_ResetTransfer(DP_CTRL_STAT, value))
            goto restore_select;
        for (attempts = 32; attempts; attempts--)
        {
            if (!SWD_ResetTransfer(DP_CTRL_STAT | DAP_TRANSFER_RnW, value))
                goto restore_select;
            if ((value[3] & 0xA0) == 0xA0)
                break;
        }
        if (!attempts)
            goto restore_select;
    }

    if (!SWD_ResetReadAP(MEM_AP_CSW, previous_csw) ||
        !SWD_ResetReadAP(MEM_AP_TAR, previous_tar))
        goto restore_select;

    // 32-bit single access to Cortex-M AIRCR (0xE000ED0C).
    value[0] = 0x02;
    value[1] = value[2] = 0;
    value[3] = 0x23;
    if (!SWD_ResetTransfer(MEM_AP_CSW, value))
        goto restore_ap;
    value[0] = 0x0C;
    value[1] = 0xED;
    value[3] = 0xE0;
    if (!SWD_ResetTransfer(MEM_AP_TAR, value) ||
        !SWD_ResetReadAP(MEM_AP_DRW, value))
        goto restore_ap;

    // Preserve PRIGROUP and write only VECTKEY and SYSRESETREQ.
    value[0] = 0x04;
    value[1] &= 0x07;
    value[2] = 0xFA;
    value[3] = 0x05;
    completed = SWD_ResetTransfer(MEM_AP_DRW, value) &&
                SWD_ResetTransfer(DP_RDBUFF | DAP_TRANSFER_RnW, NULL);

restore_ap:
    // Leave the debugger's address and auto-increment mode as they were.
    if (!SWD_ResetTransfer(MEM_AP_TAR, previous_tar))
        completed = FALSE;
    if (!SWD_ResetTransfer(MEM_AP_CSW, previous_csw))
        completed = FALSE;
    if (!SWD_ResetTransfer(DP_RDBUFF | DAP_TRANSFER_RnW, NULL))
        completed = FALSE;
restore_select:
    if (!SWD_ResetTransfer(DP_SELECT, previous_select))
        completed = FALSE;
    return completed;
}

// Generate SWJ Sequence
//   count:  sequence bits count
//   datas:   pointer to sequence bits datas
//   return: none
void SWJ_Sequence(UINT16 count, const UINT8 *datas)
{
   UINT8I val;
   UINT8I n;
   val = 0U;
   n = 0U;
   SWDIO_OUTPUT();
   while (count--)
   {
       if (n == 0U)
       {
           WDOG_COUNT = 0;
           val = *datas++;
           n = 8U;
       }
       SW_WRITE_BIT(val);
       val >>= 1;
       n--;
   }
}

void SWD_IN_Sequence(UINT8I count, UINT8 *swdi)
{
    UINT8 val, bits, bit_mask;

    SWDIO_INPUT();
    while (count)
    {
        WDOG_COUNT = 0;
        val = 0;
        for (bit_mask = 1; bit_mask && count; bit_mask <<= 1, count--)
        {
            SW_READ_BIT(bits);
            if (bits)
                val |= bit_mask;
        }
        *swdi++ = val;
    }
}

// SWD Transfer I/O
//   request: A[3:2] RnW APnDP
//   datas:    DATA[31:0]
//   return:  ACK[2:0]
UINT8I SWD_Transfer(UINT8I req, UINT8I *datas)
{
   UINT8I ack;
   UINT8I bits;
   UINT8I val;
   UINT8I parity;

   UINT8I m, n;

   WDOG_COUNT = 0; // Progress through bounded WAIT / match retries.
   /* Packet req */
   SWDIO_OUTPUT();
   parity = 0U;
   SW_WRITE_BIT(1U); /* Start Bit */
   bits = req >> 0;
   SW_WRITE_BIT(bits); /* APnDP Bit */
   parity += bits;
   bits = req >> 1;
   SW_WRITE_BIT(bits); /* RnW Bit */
   parity += bits;
   bits = req >> 2;
   SW_WRITE_BIT(bits); /* A2 Bit */
   parity += bits;
   bits = req >> 3;
   SW_WRITE_BIT(bits); /* A3 Bit */
   parity += bits;
   SW_WRITE_BIT(parity); /* Parity Bit */
   SW_WRITE_BIT(0U);     /* Stop Bit */
   SW_WRITE_BIT(1U);     /* Park Bit */

   /* Turnaround */
   SWDIO_INPUT();
   for (n = turnaround; n; n--)
   {
       SW_CLOCK_CYCLE();
   }

   /* Acknowledge res */
   SW_READ_BIT(bits);
   ack = bits << 0;
   SW_READ_BIT(bits);
   ack |= bits << 1;
   SW_READ_BIT(bits);
   ack |= bits << 2;

   if (ack == DAP_TRANSFER_OK)
   {
       /* OK res */
       /* Data transfer */
       if (req & DAP_TRANSFER_RnW)
       {
           /* Read datas */
           val = 0U;
           parity = 0U;
           for (m = 0; m < 4; m++)
           {
               for (n = 8U; n; n--)
               {
                   SW_READ_BIT(bits); /* Read RDATA[0:31] */
                   parity += bits;
                   val >>= 1;
                   val |= bits << 7;
               }
               if (datas)
               {
                   datas[m] = val;
               }
           }
           SW_READ_BIT(bits); /* Read Parity */
           if ((parity ^ bits) & 1U)
           {
               ack = DAP_TRANSFER_ERROR;
           }

           /* Turnaround */
           for (n = turnaround; n; n--)
           {
               SW_CLOCK_CYCLE();
           }
           SWDIO_OUTPUT();
       }
       else
       {
           /* Turnaround */
           for (n = turnaround; n; n--)
           {
               SW_CLOCK_CYCLE();
           }
           SWDIO_OUTPUT();
           /* Write datas */
           parity = 0U;
           for (m = 0; m < 4; m++)
           {
               val = datas[m];
               for (n = 8U; n; n--)
               {
                   SW_WRITE_BIT(val); /* Write WDATA[0:31] */
                   parity += val;
                   val >>= 1;
               }
           }
           SW_WRITE_BIT(parity); /* Write Parity Bit */
           if ((req & 0x0FU) == DP_SELECT)
               memcpy(swd_select, datas, sizeof(swd_select));
       }
       /* Idle cycles */
       n = idle_cycles;
       if (n)
       {
           SWD = 0;
           for (; n; n--)
           {
               SW_CLOCK_CYCLE();
           }
       }
       SWD = 1;
       return ((UINT8)ack);
   }

   if ((ack == DAP_TRANSFER_WAIT) || (ack == DAP_TRANSFER_FAULT))
   {
       /* WAIT or FAULT res */
       if (data_phase && ((req & DAP_TRANSFER_RnW) != 0U))
       {
           for (n = 32U + 1U; n; n--)
           {
               SW_CLOCK_CYCLE(); /* Dummy Read RDATA[0:31] + Parity */
           }
       }
       /* Turnaround */
       for (n = turnaround; n; n--)
       {
           SW_CLOCK_CYCLE();
       }
       SWDIO_OUTPUT();
       if (data_phase && ((req & DAP_TRANSFER_RnW) == 0U))
       {
           SWD = 0;
           for (n = 32U + 1U; n; n--)
           {
               SW_CLOCK_CYCLE(); /* Dummy Write WDATA[0:31] + Parity */
           }
       }
       SWD = 1;
       return ((UINT8)ack);
   }

   /* Protocol error */
   for (n = turnaround + 32U + 1U; n; n--)
   {
       SW_CLOCK_CYCLE(); /* Back off datas phase */
   }
   SWDIO_OUTPUT();
   return DAP_TRANSFER_ERROR;
}
