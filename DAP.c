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
 * Title:        DAP.c CMSIS-DAP Commands
 *
 *---------------------------------------------------------------------------*/

#include "DAP.h"
#include "Debug.H"

// Get DAP Information
//   id:      info identifier
//   info:    pointer to info datas
//   return:  number of bytes in info datas
static UINT8I DAP_Info(UINT8 id, UINT8 *info)
{
    UINT8I length = 0U;

    switch (id)
    {
    case DAP_ID_VENDOR:
        length = 0;
        break;
    case DAP_ID_PRODUCT:
        length = 0;
        break;
    case DAP_ID_SER_NUM:
        length = 0;
        break;
    case DAP_ID_PROBE_FW:
        length = sizeof(PROBE_FW_VERSION);
        memcpy(info, PROBE_FW_VERSION, length);
        break;
    case DAP_ID_FW_VER:
        length = (UINT8)sizeof(DAP_FW_VER);
        memcpy(info, DAP_FW_VER, length);
        break;
    case DAP_ID_DEVICE_VENDOR:

        break;
    case DAP_ID_DEVICE_NAME:

        break;
    case DAP_ID_CAPABILITIES:
        info[0] = DAP_PORT_SWD;
        length = 1U;
        break;
    case DAP_ID_TIMESTAMP_CLOCK:

        break;
    case DAP_ID_SWO_BUFFER_SIZE:

        break;
    case DAP_ID_PACKET_SIZE:
        info[0] = (UINT8)(DAP_PACKET_SIZE >> 0);
        info[1] = (UINT8)(DAP_PACKET_SIZE >> 8);
        length = 2U;
        break;
    case DAP_ID_PACKET_COUNT:
        info[0] = DAP_PACKET_COUNT;
        length = 1U;
        break;
    default:
        break;
    }

    return (length);
}

// Process Delay command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
static UINT8I DAP_Delay(const UINT8 *req, UINT8 *res)
{
    UINT16I delay;

    delay = (UINT16)(*(req + 0)) |
            (UINT16)(*(req + 1) << 8);

    if (delay)
        mDelayuS(delay);

    *res = DAP_OK;
    return 1;
}

// Process Host Status command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
static UINT8I DAP_HostStatus(const UINT8 *req, UINT8 *res)
{

    switch (*req)
    {
    case DAP_DEBUGGER_CONNECTED:
    case DAP_TARGET_RUNNING:
        break;
    default:
        *res = DAP_ERROR;
        return 1;
    }

    *res = DAP_OK;
    return 1;
}

// Process Connect command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
UINT8I debug_port;
static UINT8I DAP_Connect(const UINT8 *req, UINT8 *res)
{
    UINT8I port;

    if (*req == DAP_PORT_AUTODETECT)
    {
        port = DAP_DEFAULT_PORT;
    }
    else
    {
        port = *req;
    }

    switch (port)
    {
    case DAP_PORT_SWD:
        debug_port = DAP_PORT_SWD;
        PORT_SWD_SETUP();
        break;
    default:
        port = DAP_PORT_DISABLED;
        break;
    }

    *res = (UINT8)port;
    return 1;
}

// Process Disconnect command and prepare response
//   response: pointer to response datas
//   return:   number of bytes in response
static UINT8I DAP_Disconnect(UINT8 *res)
{
    debug_port = DAP_PORT_DISABLED;
    PORT_SWD_OFF();
    *res = DAP_OK;
    return (1U);
}

// Process Reset Target command and prepare response
//   response: pointer to response datas
//   return:   number of bytes in response
static UINT8I DAP_ResetTarget(UINT8 *res)
{
    res[0] = SWD_ResetTarget_Soft() ? DAP_OK : DAP_ERROR;
    res[1] = 1; // A target reset sequence is implemented.
    return 2;
}

// Process SWJ Pins command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
static UINT8 DAP_ReadPins(void)
{
    return (SWK ? DAP_SWJ_SWCLK_TCK_BIT : 0) |
           (SWD ? DAP_SWJ_SWDIO_TMS_BIT : 0) |
           (RST ? 0 : DAP_SWJ_nRESET_BIT); // Existing board polarity
}

static UINT8I DAP_SWJ_Pins(const UINT8 *req, UINT8 *res)
{
    UINT8 value = req[0];
    UINT8 select = req[1] & (DAP_SWJ_SWCLK_TCK_BIT |
                             DAP_SWJ_SWDIO_TMS_BIT | DAP_SWJ_nRESET_BIT);
    UINT32 wait = (UINT32)req[2] | ((UINT32)req[3] << 8) |
                  ((UINT32)req[4] << 16) | ((UINT32)req[5] << 24);
    UINT8 pins;

    if (select & DAP_SWJ_SWCLK_TCK_BIT)
        SWK = (value & DAP_SWJ_SWCLK_TCK_BIT) != 0;
    if (select & DAP_SWJ_SWDIO_TMS_BIT)
        SWD = (value & DAP_SWJ_SWDIO_TMS_BIT) != 0;
    if (select & DAP_SWJ_nRESET_BIT)
    {
#if DAP_HAS_NRESET_WIRE
        RST = (value & DAP_SWJ_nRESET_BIT) == 0;
#else
        if (!(value & DAP_SWJ_nRESET_BIT))
        {
            RST = 1;
        }
        else if (RST)
        {
            // A complete assert/release pair requests a reset on the six-pin probe.
            PORT_SWD_SETUP();
            if (!SWD_ResetTarget_Soft())
            {
                *res = DAP_ReadPins() & ~DAP_SWJ_nRESET_BIT;
                return 1;
            }
        }
#endif
    }

    if (wait > 3000000UL)
        wait = 3000000UL;
    pins = DAP_ReadPins();
    while (!DAP_Reset_Pending && ((pins ^ value) & select) && wait)
    {
        mDelayuS(1);
        wait--;
        if ((UINT8)wait == 0)
            WDOG_COUNT = 0;
        pins = DAP_ReadPins();
    }
    *res = pins;
    return 1;
}

static UINT8I DAP_SWJ_Clock(const UINT8 *req, UINT8 *res)
{
    UINT32 frequency = (UINT32)req[0] | ((UINT32)req[1] << 8) |
                       ((UINT32)req[2] << 16) | ((UINT32)req[3] << 24);

    *res = SWD_SetClock(frequency) ? DAP_OK : DAP_ERROR;
    return 1;
}

// Process SWJ Sequence command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
static UINT8I DAP_SWJ_Sequence(const UINT8 *req, UINT8 *res, UINT8 length)
{
    UINT16 count = *req++;

    if (count == 0U)
        count = 256U;
    if (length < 1U + (count + 7U) / 8U)
    {
        *res = DAP_ERROR;
        return 1;
    }
    SWJ_Sequence(count, req);
    *res = DAP_OK;
		

    return 1;
}

// Process SWD Configure command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
UINT8I turnaround = 1;
UINT8I data_phase;
static UINT8I DAP_SWD_Configure(const UINT8 *req, UINT8 *res)
{
    UINT8I value;

    value = *req;
    turnaround = (value & 0x03U) + 1U;
    data_phase = (value & 0x04U) ? 1U : 0U;
		
    *res = DAP_OK;
    return 1;
}

// Process SWD Sequence command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)

static UINT8I DAP_SWD_Sequence(const UINT8 *req, UINT8 *res, UINT8 length)
{
    UINT8 i, info, bits, bytes;
    UINT8 used = 1U;
    UINT8 response_size = 1U;

    // Check both packet budgets before emitting any clocks.
    *res = DAP_ERROR;
    if (!length)
        return 1;
    for (i = 0; i < req[0]; i++)
    {
        if (used >= length)
            return 1;
        info = req[used++];
        bits = info & SWD_SEQUENCE_CLK;
        bytes = bits ? (bits + 7U) / 8U : 8U;
        if (info & SWD_SEQUENCE_DIN)
            response_size += bytes;
        else
            used += bytes;
        if (used > length || response_size > DAP_PACKET_SIZE - 1U)
            return 1;
    }

    *res++ = DAP_OK;
    used = 1U;
    for (i = 0; i < req[0]; i++)
    {
        info = req[used++];
        bits = info & SWD_SEQUENCE_CLK;
        if (!bits)
            bits = 64U;
        bytes = (bits + 7U) / 8U;
        if (info & SWD_SEQUENCE_DIN)
        {
            SWD_IN_Sequence(bits, res);
            res += bytes;
        }
        else
        {
            SWJ_Sequence(bits, req + used);
            used += bytes;
        }
    }
    return response_size;
}

// Process Transfer Configure command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
UINT8I idle_cycles;
UINT16I retry_count;
UINT16I match_retry;

static UINT8I DAP_TransferConfigure(const UINT8 *req, UINT8 *res)
{

    idle_cycles = *(req + 0);
    retry_count = (UINT16I) * (req + 1) |
                  (UINT16I)(*(req + 2) << 8);
    match_retry = (UINT16I) * (req + 3) |
                  (UINT16I)(*(req + 4) << 8);

    *res = DAP_OK;
    return 1;
}

// Process SWD Transfer command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)

UINT8I datas[4];
UINT8I match_mask[4];
UINT8I match_value[4];
volatile UINT8I DAP_TransferAbort = 0U;

void DAP_ResetSession(void)
{
    PORT_SWD_OFF();
    SWD_SetClock(1000000UL);
    debug_port = DAP_PORT_DISABLED;
    turnaround = 1;
    data_phase = 0;
    idle_cycles = 0;
    retry_count = 0;
    match_retry = 0;
    memset(match_mask, 0, sizeof(match_mask));
    DAP_LED_Activity = FALSE;
}
UINT8I request_count;
UINT8I request_value;
UINT8I response_count;
UINT8I response_value;
UINT16I retry;
static UINT8I DAP_SWD_Transfer(const UINT8 *req, UINT8 *res, UINT8 length)
{
    UINT16 matches_left;
    UINT8 *response_head;
    UINT8 used = 2U;
    UINT8 response_size = 3U; // Command ID, transfer count and ACK.
    UINT8 index;

    UINT8I post_read;
    UINT8I check_write;
    // Validate the complete request before any SWD writes or posted reads.
    res[0] = 0;
    res[1] = DAP_TRANSFER_ERROR;
    if (length < 2U)
        return 2;
    for (index = 0; index < req[1]; index++)
    {
        if (used >= length)
            return 2;
        request_value = req[used++];
        if ((request_value & (DAP_TRANSFER_RnW | DAP_TRANSFER_MATCH_VALUE)) == DAP_TRANSFER_RnW)
            response_size += 4U;
        else
            used += 4U;
        if (used > length || response_size > DAP_PACKET_SIZE)
            return 2;
    }

    response_count = 0U;
    response_value = 0U;
    response_head = res;
    res += 2;


    post_read = 0U;
    check_write = 0U;

    req++; // Ignore DAP index

    request_count = *req++;
    for (; request_count != 0U; request_count--)
    {
        request_value = *req++;
        if ((request_value & DAP_TRANSFER_RnW) != 0U)
        {
            // Read registers
            if (post_read)
            {
                // Read was posted before
                retry = retry_count;
                if ((request_value & (DAP_TRANSFER_APnDP | DAP_TRANSFER_MATCH_VALUE)) == DAP_TRANSFER_APnDP)
                {
                    // Read previous AP datas and post next AP read
                    do
                    {
                        response_value = SWD_Transfer(request_value, &datas);
                    }
                    while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                }
                else
                {
                    // Read previous AP datas
                    do
                    {
                        response_value = SWD_Transfer(DP_RDBUFF | DAP_TRANSFER_RnW, &datas);
                    }
                    while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                    post_read = 0U;
                }
                if (response_value != DAP_TRANSFER_OK)
                {
                    break;
                }
                // Store previous AP datas
                *res++ = (UINT8)datas[0];
                *res++ = (UINT8)datas[1];
                *res++ = (UINT8)datas[2];
                *res++ = (UINT8)datas[3];
            }
            if ((request_value & DAP_TRANSFER_MATCH_VALUE) != 0U)
            {
                // Read with value match
                match_value[0] = (UINT8)(*(req + 0));
                match_value[1] = (UINT8)(*(req + 1));
                match_value[2] = (UINT8)(*(req + 2));
                match_value[3] = (UINT8)(*(req + 3));
                req += 4;
                matches_left = match_retry;
                if ((request_value & DAP_TRANSFER_APnDP) != 0U)
                {
                    // Post AP read
                    retry = retry_count;
                    do
                    {
                        response_value = SWD_Transfer(request_value, NULL);
                    }
                    while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                    if (response_value != DAP_TRANSFER_OK)
                    {
                        break;
                    }
                }
                do
                {
                    // Read registers until its value matches or retry counter expires
                    retry = retry_count;
                    do
                    {
                        response_value = SWD_Transfer(request_value, &datas);
                    }
                    while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                    if (response_value != DAP_TRANSFER_OK)
                        break;
                    if ((datas[0] & match_mask[0]) == match_value[0] &&
                        (datas[1] & match_mask[1]) == match_value[1] &&
                        (datas[2] & match_mask[2]) == match_value[2] &&
                        (datas[3] & match_mask[3]) == match_value[3])
                        break;
                    if (!matches_left || DAP_TransferAbort)
                    {
                        response_value |= DAP_TRANSFER_MISMATCH;
                        break;
                    }
                    matches_left--;
                } while (1);
                if (response_value != DAP_TRANSFER_OK)
                {
                    break;
                }
            }
            else
            {
                // Normal read
                retry = retry_count;
                if ((request_value & DAP_TRANSFER_APnDP) != 0U)
                {
                    // Read AP registers
                    if (post_read == 0U)
                    {
                        // Post AP read
                        do
                        {
                            response_value = SWD_Transfer(request_value, NULL);
                        }
                        while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                        if (response_value != DAP_TRANSFER_OK)
                        {
                            break;
                        }
                        post_read = 1U;
                    }
                }
                else
                {
                    // Read DP register
                    do
                    {
                        response_value = SWD_Transfer(request_value, &datas);
                    }
                    while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                    if (response_value != DAP_TRANSFER_OK)
                    {
                        break;
                    }

                    // Store datas
                    *res++ = datas[0];
                    *res++ = datas[1];
                    *res++ = datas[2];
                    *res++ = datas[3];
                }
            }
            check_write = 0U;
        }
        else
        {
            // Write register
            if (post_read)
            {
                // Read previous datas
                retry = retry_count;
                do
                {
                    response_value = SWD_Transfer(DP_RDBUFF | DAP_TRANSFER_RnW, &datas);
                }
                while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                if (response_value != DAP_TRANSFER_OK)
                {
                    break;
                }
                // Store previous datas
                *res++ = datas[0];
                *res++ = datas[1];
                *res++ = datas[2];
                *res++ = datas[3];
                post_read = 0U;
            }
            // Load datas
            datas[0] = (UINT8)(*(req + 0));
            datas[1] = (UINT8)(*(req + 1));
            datas[2] = (UINT8)(*(req + 2));
            datas[3] = (UINT8)(*(req + 3));
            req += 4;
            if ((request_value & DAP_TRANSFER_MATCH_MASK) != 0U)
            {
                // Write match mask
                match_mask[0] = datas[0];
                match_mask[1] = datas[1];
                match_mask[2] = datas[2];
                match_mask[3] = datas[3];
                response_value = DAP_TRANSFER_OK;
            }
            else
            {
                // Write DP/AP register
                retry = retry_count;
                do
                {
                    response_value = SWD_Transfer(request_value, &datas);
                }
                while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
                if (response_value != DAP_TRANSFER_OK)
                {
                    break;
                }

                check_write = 1U;
            }
        }
        response_count++;
        if (DAP_TransferAbort)
        {
            break;
        }
    }

    if (response_value == DAP_TRANSFER_OK)
    {
        if (post_read)
        {
            // Read previous datas
            retry = retry_count;
            do
            {
                response_value = SWD_Transfer(DP_RDBUFF | DAP_TRANSFER_RnW, &datas);
            }
            while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
            if (response_value != DAP_TRANSFER_OK)
            {
                goto end;
            }
            // Store previous datas
            *res++ = (UINT8)datas[0];
            *res++ = (UINT8)datas[1];
            *res++ = (UINT8)datas[2];
            *res++ = (UINT8)datas[3];
        }
        else if (check_write)
        {
            // Check last write
            retry = retry_count;
            do
            {
                response_value = SWD_Transfer(DP_RDBUFF | DAP_TRANSFER_RnW, NULL);
            }
            while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
        }
    }

end:
    *(response_head + 0) = (UINT8)response_count;
    *(response_head + 1) = (UINT8)response_value;

    return ((UINT8I)(res - response_head));
}

// Process Dummy Transfer command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
//static UINT8 DAP_Dummy_Transfer(const UINT8 *req, UINT8 *res)
//{
//  UINT8 *request_head;
//  UINT8 request_count;
//  UINT8 request_value;

//  request_head = req;

//  req++; // Ignore DAP index

//  request_count = *req++;

//  for (; request_count != 0U; request_count--)
//  {
//    // Process dummy requests
//    request_value = *req++;
//    if ((request_value & DAP_TRANSFER_RnW) != 0U)
//    {
//      // Read registers
//      if ((request_value & DAP_TRANSFER_MATCH_VALUE) != 0U)
//      {
//        // Read with value match
//        req += 4;
//      }
//    }
//    else
//    {
//      // Write registers
//      req += 4;
//    }
//  }

//  *(res + 0) = 0U; // res count
//  *(res + 1) = 0U; // res value

//  return 2;
//}

// Process SWD Transfer Block command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response
static UINT8I DAP_SWD_TransferBlock(const UINT8 *req, UINT8 *res, UINT8 length)
{

    UINT8 *response_head;
    UINT16 block_count;

    response_count = 0U;
    response_value = 0U;
    response_head = res;
    res += 3;


    if (length < 4U)
    {
        response_value = DAP_TRANSFER_ERROR;
        goto end;
    }
    block_count = (UINT16)req[1] | ((UINT16)req[2] << 8);
    request_value = req[3];
    req += 4;
    if (!block_count)
        goto end;
    if (block_count > ((request_value & DAP_TRANSFER_RnW) ?
                       (DAP_PACKET_SIZE - 4U) / 4U : (length - 4U) / 4U))
    {
        response_value = DAP_TRANSFER_ERROR;
        goto end;
    }
    request_count = (UINT8)block_count;
    if ((request_value & DAP_TRANSFER_RnW) != 0U)
    {
        // Read register block
        if ((request_value & DAP_TRANSFER_APnDP) != 0U)
        {
            // Post AP read
            retry = retry_count;
            do
            {
                response_value = SWD_Transfer(request_value, NULL);
            }
            while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
            if (response_value != DAP_TRANSFER_OK)
            {
                goto end;
            }
        }
        while (request_count--)
        {
            // Read DP/AP register
            if ((request_count == 0U) && ((request_value & DAP_TRANSFER_APnDP) != 0U))
            {
                // Last AP read
                request_value = DP_RDBUFF | DAP_TRANSFER_RnW;
            }
            retry = retry_count;
            do
            {
                response_value = SWD_Transfer(request_value, &datas);
            }
            while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
            if (response_value != DAP_TRANSFER_OK)
            {
                goto end;
            }
            // Store datas
            *res++ = (UINT8)datas[0];
            *res++ = (UINT8)datas[1];
            *res++ = (UINT8)datas[2];
            *res++ = (UINT8)datas[3];
            response_count++;
        }
    }
    else
    {
        // Write register block
        while (request_count--)
        {
            // Load datas
            datas[0] = (UINT8)(*(req + 0));
            datas[1] = (UINT8)(*(req + 1));
            datas[2] = (UINT8)(*(req + 2));
            datas[3] = (UINT8)(*(req + 3));

            req += 4;
            // Write DP/AP register
            retry = retry_count;
            do
            {
                response_value = SWD_Transfer(request_value, &datas);
            }
            while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
            if (response_value != DAP_TRANSFER_OK)
            {
                goto end;
            }
            response_count++;
        }
        // Check last write
        retry = retry_count;
        do
        {
            response_value = SWD_Transfer(DP_RDBUFF | DAP_TRANSFER_RnW, NULL);
        }
        while ((response_value == DAP_TRANSFER_WAIT) && retry-- && !DAP_TransferAbort);
    }

end:
    *(response_head + 0) = (UINT8)(response_count >> 0);
    *(response_head + 1) = (UINT8)(response_count >> 8);
    *(response_head + 2) = (UINT8)response_value;

    return ((UINT8I)(res - response_head));
}

// Process Transfer Block command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
static UINT8I DAP_TransferBlock(const UINT8 *req, UINT8 *res, UINT8 length)
{
    UINT8I num;

    switch (debug_port)
    {
    case DAP_PORT_SWD:
        num = DAP_SWD_TransferBlock(req, res, length);
        break;

    default:
        *(res + 0) = 0U; // res count [7:0]
        *(res + 1) = 0U; // res count[15:8]
        *(res + 2) = 0U; // res value
        num = 3U;
        break;
    }

    return (num);
}

// Process SWD Write ABORT command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response
static UINT8I DAP_SWD_WriteAbort(const UINT8 *req, UINT8 *res)
{
    // Load datas (Ignore DAP index)
    datas[0] = (UINT8I)(*(req + 1));
    datas[1] = (UINT8I)(*(req + 2));
    datas[2] = (UINT8I)(*(req + 3));
    datas[3] = (UINT8I)(*(req + 4));

    // Write Abort register
    SWD_Transfer(DP_ABORT, &datas);

    *res = DAP_OK;
    return (1U);
}

// Process Write ABORT command and prepare response
//   request:  pointer to request datas
//   response: pointer to response datas
//   return:   number of bytes in response (lower 16 bits)
//             number of bytes in request (upper 16 bits)
static UINT8I DAP_WriteAbort(const UINT8 *req, UINT8 *res)
{
    UINT8I num;

    switch (debug_port)
    {
    case DAP_PORT_SWD:
        num = DAP_SWD_WriteAbort(req, res);
        break;

    default:
        *res = DAP_ERROR;
        num = 1U;
        break;
    }
    return num;
}

// DAP Thread.
void DAP_Thread(void)
{
    UINT8I num;

    if (Ep2Oi != Ep2Oo && DAP_NEXT_SLOT(Ep3Ii) != Ep3Io && !DAP_Reset_Pending)
    {
        PUINT8 req = &Ep2BufferO[Ep2Oo];
        PUINT8 res = &Ep3BufferI[Ep3Ii];
        UINT8 length = Ep2Os[Ep2Oo >> 6] - 1U; // Exclude command ID.
        EA = 0;
        if (DAP_Reset_Pending)
        {
            EA = 1;
            return;
        }
        DAP_TransferAbort = 0;
        EA = 1;

        *res++ = *req;
        switch (*req++)
        {
        case ID_DAP_Transfer:
            DAP_LED_Activity = TRUE;
            num = DAP_SWD_Transfer(req, res, length);
            break;

        case ID_DAP_TransferBlock:
            DAP_LED_Activity = TRUE;
            num = DAP_TransferBlock(req, res, length);
            break;

        case ID_DAP_Info:
            num = DAP_Info(*req, res + 1);
            *res = (UINT8)num;
            num++;
            break;

        case ID_DAP_HostStatus:
            num = DAP_HostStatus(req, res);
            break;

        case ID_DAP_Connect:
            num = DAP_Connect(req, res);
            break;

        case ID_DAP_Disconnect:
            num = DAP_Disconnect(res);
            break;

        case ID_DAP_Delay:
            num = DAP_Delay(req, res);
            break;

        case ID_DAP_ResetTarget:
            num = DAP_ResetTarget(res);
            break;

        case ID_DAP_SWJ_Pins:
            num = DAP_SWJ_Pins(req, res);
            break;

        case ID_DAP_SWJ_Clock:
            num = DAP_SWJ_Clock(req, res);
            break;

        case ID_DAP_SWJ_Sequence:
            num = DAP_SWJ_Sequence(req, res, length);
            break;

        case ID_DAP_SWD_Configure:
            num = DAP_SWD_Configure(req, res);
            break;

        case ID_DAP_SWD_Sequence:
            num = DAP_SWD_Sequence(req, res, length);
            break;

        case ID_DAP_TransferConfigure:
            num = DAP_TransferConfigure(req, res);
            break;

        case ID_DAP_WriteABORT:
            num = DAP_WriteAbort(req, res);
            break;
        
        case ID_DAP_ExecuteCommands:
        case ID_DAP_QueueCommands:
        default:
            *(res - 1) = ID_DAP_Invalid;
            num = 1;
            break;
        }

#ifdef DAP_USE_HID_FW_V1
        if (num < DAP_PACKET_SIZE - 1)
            memset(&Ep3BufferI[Ep3Ii + num + 1], 0, DAP_PACKET_SIZE - num - 1);
#endif
        EA = 0;
        if (!DAP_Reset_Pending)
        {
#ifdef DAP_USE_HID_FW_V1
            Ep3Is[Ep3Ii >> 6] = DAP_PACKET_SIZE;
#else
            Ep3Is[Ep3Ii >> 6] = num + 1;
#endif
            Ep3Ii = DAP_NEXT_SLOT(Ep3Ii);
            Ep2Oo = DAP_NEXT_SLOT(Ep2Oo);
#ifndef DAP_USE_HID_FW_V1
            if ((UEP2_CTRL & MASK_UEP_R_RES) == UEP_R_RES_NAK)
                UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
#endif
        }
        EA = 1;
    }
}
