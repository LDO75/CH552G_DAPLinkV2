#ifndef __UART_H__
#define __UART_H__

#include "CH552.H"

#define CDC_PACKET_SIZE 64

extern UINT8X Ep1BufferO[CDC_PACKET_SIZE];
extern UINT8X Ep1BufferI[CDC_PACKET_SIZE];

void UART_Init(void);
BOOL UART_RequestLineCoding(const UINT8X *coding);
BOOL UART_ApplyLineCoding(void);
void UART_Reset_USB(void);
void UART_Get_USB_Data(UINT8 count);
void UART_USB_In_Complete(void);
void UART_Send_USB_Data(BOOL allow_out);

#endif
