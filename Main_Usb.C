
/********************************** (C) COPYRIGHT *******************************
* File Name          :CompatibilityHID.C
* Author             : WCH
* Version            : V1.2
* Date               : 2018/02/28
* Description        : CH554模拟HID兼容设备，支持中断上下传，支持控制端点上下传，支持设置全速，低速
*******************************************************************************/

#include "CH552.H"
#include "Debug.H"
#include "DAP.h"
#include "Uart.H"
#include "Uart1Dbg.H"

#define USE_DAPLINK
#define Fullspeed 1
#define THIS_ENDP0_SIZE 64

UINT8X Ep0Buffer[THIS_ENDP0_SIZE] _at_ 0x0000;      //端点0 OUT&IN缓冲区，必须是偶地址
// EP4 IN uses the 64 bytes immediately after EP0.
UINT8X Ep4BufferI[THIS_ENDP0_SIZE] _at_ 0x0040;
UINT8X Ep1BufferO[THIS_ENDP0_SIZE] _at_ 0x0080;     //端点1 OUT双缓冲区,必须是偶地址 Not Change!!!!!!
UINT8X Ep1BufferI[THIS_ENDP0_SIZE] _at_ 0x00C0;     //端点1 IN双缓冲区,必须是偶地址 Not Change!!!!!!

//100,140,180,1C0
UINT8X Ep2BufferO[4 * THIS_ENDP0_SIZE] _at_ 0x0100; //端点2 OUT双缓冲区,必须是偶地址
//200,240,280,2C0
UINT8X Ep3BufferI[4 * THIS_ENDP0_SIZE] _at_ 0x0200; //端点3 IN双缓冲区,必须是偶地址

volatile BOOL DAP_LED_Activity;
volatile BOOL DAP_Reset_Pending;
volatile UINT8I Ep2Oi, Ep2Oo, Ep3Io;
UINT8I Ep3Ii;
volatile UINT8I Ep2Os[4]; // Actual OUT packet lengths, indexed by queue slot.
UINT8I Ep3Is[4];
PUINT8 pDescr;                                      //USB配置标志
volatile BOOL Endp3Busy;
volatile UINT8I UsbConfig;
volatile UINT8I SetupReq;
UINT8I SetupLen;
static BOOL ep0_need_zlp;
#define CDC_CONTROL_INTERFACE 1
#define CDC_DATA_INTERFACE 2
#define CDC_SET_LINE_CODING 0x20
#define CDC_GET_LINE_CODING 0x21
#define CDC_SET_CONTROL_LINE_STATE 0x22
#define USB_MS_OS_REQUEST 0x20
#define USB_MS_OS_DESCRIPTOR_IN 0xFC
#define USB_SERIAL_DESCRIPTOR_IN 0xFB
#define USB_SERIAL_DESCRIPTOR_INDEX 3
#define USB_MS_OS_STRING_INDEX 0xEE
#define MS_OS_20_LENGTH 178
#ifdef DAP_USE_HID_FW_V1
UINT8 HIDIdle;
#endif
#define CDC_LINE_CODING_OUT 0xFE
#define CDC_LINE_CODING_PENDING 0xFD
static UINT8I pending_line_coding[7];

#define UsbSetupBuf ((PUSB_SETUP_REQ)Ep0Buffer)

/*HID类报表描述符*/
UINT8C HIDRepDesc[] =
{
    0x06, 0x00, 0XFF,   //Usage Page (Vendor-Defined 1)	
    0x09, 0x01,         //Usage (Vendor-Defined 1)		
    0xA1, 0x01,         //Collection (Application)		
    0x15, 0x00,         //Logical Minimum (0)			
    0x26, 0xFF, 0X00,   //Logical Maximum (255)		
    0x75, 0x08,         //Report Size (8)				
    0x95, 0x40,         //Report Count (64)			
    0x09, 0x01,         //Usage (Vendor-Defined 1)					
    0x81, 0x02,         //Input (Data,Var,Abs,NWrp,Lin,Pref,NNul,Bit)	
    0x95, 0x40,         //Report Count (64)									
    0x09, 0x01,         //Usage (Vendor-Defined 1)							
    0x91, 0x02,         //Output (Data,Var,Abs,NWrp,Lin,Pref,NNul,NVol,Bit)	
    0x95, 0x40,         //Report Count (64)									
    0x09, 0x01,         //Usage (Vendor-Defined 1)							
    0xB1, 0x02,         //Feature (Data,Var,Abs,NWrp,Lin,Pref,NNul,NVol,Bit)	
    0xC0                //End Collection											
};

UINT8C DevDesc[] =
{
    0x12,               // bLength
    0x01,               // bDescriptorType
#ifdef DAP_USE_HID_FW_V1
    0x00, 0x02,
#else
    0x01, 0x02,          // Advertise the BOS descriptor to Windows.
#endif
    0xEF, 0x02, 0x01,   // Composite device with an IAD
    THIS_ENDP0_SIZE,
    0x28, 
    0x0D, 
    0x04,
    0x02,
#ifdef DAP_USE_HID_FW_V1
    0x00, 0x01,          // bcdDevice 1.00
#else
    0x03, 0x01,          // bcdDevice 1.03, MS OS 2.0 + WCID
#endif
    0x01,
    0x02,
    0x03, 
    0x01
};

#define USB_DESCSIZE_CONFIG_H 0

// Configuration Descriptor and Interface Descriptor
code const UINT8C CfgDesc[] =
{
/**********************Configuration Descriptor*********************/
	9,					// Length of the descriptor
	0x02,				// Type: Configuration Descriptor
	// Total length of this and following descriptors
#ifdef USE_DAPLINK  // Total L
#ifdef DAP_USE_HID_FW_V1 
    0x6B,	// Actual size of your CfgDesc, set according to your configuration
#else
    0x62,               // Total L
#endif
#else
    0x4B,
#endif
    0x00,               // Total H
#ifdef USE_DAPLINK
	3,		            // Number of interfaces hid+cdc+cdcctrl
#else
    2,                  // Number of interfaces cdc+cdcctrl
 #endif
	0x01, 			    // Value used to select this configuration
	0x00,				// Index of corresponding string descriptor
	0x80,				// Attributes, D7 must be 1, D6 Self-powered, D5 Remote Wakeup, D4-D0=0
	0x32,				// Max current drawn by device, in units of 2mA
    
/**********************HID or WINUSB*********************/
#ifdef USE_DAPLINK
    0x09,
    0x04,
    0x00,
    0x00,
    0x02,
#ifdef DAP_USE_HID_FW_V1
	0x03,               // bInterfaceClass
#else
	0xFF,               // bInterfaceClass
#endif
    0x00,
    0x00,
    0x04,

#ifdef DAP_USE_HID_FW_V1
    // HID Descriptor
    0x09,               // bLength
    0x21,               // bDescriptorType
    0x10, 0x00,         // HID Class Spec
    0x00,               // H/W target country.
    0x01,               // Number of HID class descriptors to follow.
    0x22,       // Descriptor type.
    sizeof(HIDRepDesc) & 0xFF, sizeof(HIDRepDesc) >> 8,  // Total length of report descriptor.
#endif

    //端点描述符
    0x07,
    0x05,
    0x02,
#ifdef DAP_USE_HID_FW_V1 //切换通讯方式，HID属于中断通讯，WinUsb属于块
    0x03,                     	// bmAttributes
#else
    0x02,                     	// bmAttributes
#endif
    0x40,
    0x00,
    0x01,
    
    //端点描述符
    0x07,
    0x05,
    0x83,
#ifdef DAP_USE_HID_FW_V1 //切换通讯方式，HID属于中断通讯，WinUsb属于块
    0x03,                     	// bmAttributes
#else
    0x02,                     	// bmAttributes
#endif
    0x40,
    0x00,
    0x01,
#endif

/************************CDC*************************/
    // Interface Association Descriptor (CDC)
	8,					// Length of the descriptor
	0x0B,				// Type: Interface Association Descriptor (IAD)
	CDC_CONTROL_INTERFACE,	// First interface: 0 in this case, see following ,gw Interface descriptor (CDC)data and ctrl
	0x02, 				// Total number of grouped interfaces
	0x02, 				// bFunctionClass
	0x02, 				// bFunctionSubClass
	0x01, 				// bFunctionProtocol
	0x03, 				// Index of string descriptor describing this function

	// Interface descriptor (CDC) Control
	9,					// Length of the descriptor
	0x04,				// Type: Interface Descriptor
	CDC_CONTROL_INTERFACE,				// Interface ID
	0x00,				// Alternate setting
	0x01,				// Number of Endpoints
	0x02,				// Interface class code - Communication Interface Class
	0x02,				// Subclass code - Abstract Control Model
	0x01,				// Protocol code - AT Command V.250 protocol
	0x00,				// Index of corresponding string descriptor (On Windows, it is called "Bus reported device description")

	// Header Functional descriptor (CDC)
	5,					// Length of the descriptor
	0x24,				// bDescriptortype, CS_INTERFACE
	0x00,				// bDescriptorsubtype, HEADER
	0x10,0x01,			// bcdCDC

	// Call Management Functional Descriptor (CDC)
	5,					// Length of the descriptor
	0x24,				// bDescriptortype, CS_INTERFACE
	0x01,				// bDescriptorsubtype, Call Management Functional Descriptor
	0x00,				// bmCapabilities
	// Bit0: Does not handle call management
	// Bit1: Call Management over Comm Class interface
	CDC_DATA_INTERFACE,				// Data Interfaces

	// Abstract Control Management (CDC)
	4,					// Length of the descriptor
	0x24,				// bDescriptortype, CS_INTERFACE
	0x02,				// bDescriptorsubtype, Abstract Control Management
	0x02,				// bmCapabilities
	// Bit0: CommFeature
	// Bit1: LineStateCoding  Device supports the request combination of
	// Set_Line_Coding,	Set_Control_Line_State, Get_Line_Coding, and the notification Serial_State.
	// Bit2: SendBreak
	// Bit3: NetworkConnection
	// Set_Line_Coding  Set_Control_Line_State  Get_Line_Coding  Serial_State

	// Union Functional Descriptor (CDC)
	5,					// Length of the descriptor
	0x24,				// bDescriptortype, CS_INTERFACE
	0x06,				// bDescriptorSubtype: Union func desc
	CDC_CONTROL_INTERFACE,				// bMasterInterface: Communication class interface
	CDC_DATA_INTERFACE,				// bSlaveInterface0: Data Class Interface

	// EndPoint descriptor (CDC Upload, Interrupt)
	7,					// Length of the descriptor
	0x05,				// Type: Endpoint Descriptor
	0x84,				// Endpoint: D7: 0-Out 1-In, D6-D4=0, D3-D0 Endpoint number
	0x03,				// Attributes:
						// D1:0 Transfer type: 00 = Control 01 = Isochronous 10 = Bulk 11 = Interrupt
						// 			The following only apply to isochronous endpoints. Else set to 0.
						// D3:2 Synchronization Type: 00 = No Synchronization 01 = Asynchronous 10 = Adaptive 11 = Synchronous
						// D5:4	Usage Type: 00 = Data endpoint 01 = Feedback endpoint 10 = Implicit feedback Data endpoint 11 = Reserved
						// D7:6 = 0
	0x10, 0x00,			// Maximum packet size can be handled
	0x40,				// Interval for polling, in units of 1 ms for low/full speed

	// Interface descriptor (CDC) Data
	9,					// Length of the descriptor
	0x04,				// Type: Interface Descriptor
	CDC_DATA_INTERFACE,				// Interface ID
	0x00,				// Alternate setting
	0x02,				// Number of Endpoints
	0x0a,				// Interface class code
	0x00,				// Subclass code
	0x00,				// Protocol code
	0x00,				// Index of corresponding string descriptor (On Windows, it is called "Bus reported device description")

	// EndPoint descriptor (CDC Upload, Bulk)
	7,					// Length of the descriptor
	0x05,				// Type: Endpoint Descriptor
	0x01,				// Endpoint: D7: 0-Out 1-In, D6-D4=0, D3-D0 Endpoint number
	0x02,				// Attributes:
						// D1:0 Transfer type: 00 = Control 01 = Isochronous 10 = Bulk 11 = Interrupt
						// 			The following only apply to isochronous endpoints. Else set to 0.
						// D3:2 Synchronization Type: 00 = No Synchronization 01 = Asynchronous 10 = Adaptive 11 = Synchronous
						// D5:4	Usage Type: 00 = Data endpoint 01 = Feedback endpoint 10 = Implicit feedback Data endpoint 11 = Reserved
						// D7:6 = 0
	0x40, 0x00,			// Maximum packet size can be handled
	0x00,				// Interval for polling, in units of 1 ms for low/full speed

	// EndPoint descriptor (CDC Upload, Bulk)
	7,				// Length of the descriptor
	0x05,				// Type: Endpoint Descriptor
	0x81,				// Endpoint: D7: 0-Out 1-In, D6-D4=0, D3-D0 Endpoint number
	0x02,				// Attributes:
						// D1:0 Transfer type: 00 = Control 01 = Isochronous 10 = Bulk 11 = Interrupt
						// 			The following only apply to isochronous endpoints. Else set to 0.
						// D3:2 Synchronization Type: 00 = No Synchronization 01 = Asynchronous 10 = Adaptive 11 = Synchronous
						// D5:4	Usage Type: 00 = Data endpoint 01 = Feedback endpoint 10 = Implicit feedback Data endpoint 11 = Reserved
						// D7:6 = 0
	0x40, 0x00,			// Maximum packet size can be handled
	0x00,				// Interval for polling, in units of 1 ms for low/full speed
};

UINT16I USB_STATUS = 0;

UINT8I LineCoding[7] = {0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08}; //初始化波特率为115200，1停止位，无校验，8数据位。

code const UINT8C LangDesc[] = {
	4, 0x03,		// Length = 4 bytes, String Descriptor (0x03) 
	0x09, 0x04	    // 0x0409 English - United States
};

static const UINT8C serial_prefix[] = {'C', 0, 'H', 0, '5', 0, '5', 0, '2', 0};
static const UINT8C serial_hex[] = "0123456789ABCDEF";

static UINT8 USB_BuildSerialNumber(void)
{
    UINT8 i, value, offset = 2 + sizeof(serial_prefix);

    memcpy(Ep0Buffer + 2, serial_prefix, sizeof(serial_prefix));
    // Read the factory 40-bit UID from code flash, most significant byte first.
    // The reserved byte at ROM_CHIP_ID_HX + 1 is not part of the UID.
    for (i = 0; i < 5; i++)
    {
        value = *((UINT8C *)(i ? ROM_CHIP_ID_HI + 2U - i : ROM_CHIP_ID_HX));
        Ep0Buffer[offset++] = serial_hex[value >> 4];
        Ep0Buffer[offset++] = 0;
        Ep0Buffer[offset++] = serial_hex[value & 0x0F];
        Ep0Buffer[offset++] = 0;
    }
#ifdef DAP_USE_HID_FW_V1
    Ep0Buffer[offset++] = 'H';
#else
    Ep0Buffer[offset++] = 'W';
    Ep0Buffer[offset++] = 0;
    Ep0Buffer[offset++] = '3';  // Re-enumerate devices installed with the previous descriptors.
#endif
    Ep0Buffer[offset++] = 0;
    Ep0Buffer[0] = offset;
    Ep0Buffer[1] = 0x03;
    return offset;
}

code const UINT8C i_Product[] = {
	36, 0x03,   // Length = 36 bytes, String Descriptor (0x03)
    'D', 0, 'A', 0, 'P', 0, 'L', 0, 'i', 0, 'n', 0, 'k', 0, ' ', 0,
    'C', 0, 'M', 0, 'S', 0, 'I', 0, 'S', 0, '-', 0, 'D', 0, 'A', 0,
    'P', 0
};

code const UINT8C i_Manufacturer[] = {
	 8, 0x03, 	// Length = 8 bytes, String Descriptor (0x03)
	'A', 0x00, 'R', 0x00, 'M', 0x00
};

//CDC
code const UINT8C i_CdcString[] =
{
    30, 0x03,
    'D', 0, 'A', 0, 'P', 0, 'L', 0, 'i', 0, 'n', 0, 'k', 0, '-', 0, 'C', 0, 'D', 0, 'C', 0, 'E', 0, 'x', 0, 't', 0
};

// 接口: CMSIS-DAP
UINT8C i_Interface[] =
{
    26,
    0x03,
    'C', 0, 'M', 0, 'S', 0, 'I', 0, 'S', 0, '-', 0, 'D', 0, 'A', 0,
    'P', 0, ' ', 0, 'v', 0, 
    #ifdef DAP_USE_HID_FW_V1
    '1', 0
    #else
    '2', 0
    #endif
};

code const UINT8C* StringDescs[] = {	
	LangDesc,		//[0]
	i_Manufacturer,	//[1]
	i_Product,		//[2]
	NULL,		// [3] Serial number is generated in the EP0 buffer.
    i_Interface,    //[4]
    i_CdcString,    //[5]
};

#ifndef DAP_USE_HID_FW_V1
#define MS_GUID_NAME \
    'D', 0, 'e', 0, 'v', 0, 'i', 0, 'c', 0, 'e', 0, \
    'I', 0, 'n', 0, 't', 0, 'e', 0, 'r', 0, 'f', 0, 'a', 0, 'c', 0, 'e', 0, \
    'G', 0, 'U', 0, 'I', 0, 'D', 0, 's', 0, 0, 0
#define MS_GUID_VALUE \
    '{', 0, \
    'C', 0, 'D', 0, 'B', 0, '3', 0, 'B', 0, '5', 0, 'A', 0, 'D', 0, '-', 0, \
    '2', 0, '9', 0, '3', 0, 'B', 0, '-', 0, \
    '4', 0, '6', 0, '6', 0, '3', 0, '-', 0, \
    'A', 0, 'A', 0, '3', 0, '6', 0, '-', \
    0, '1', 0, 'A', 0, 'A', 0, 'E', 0, '4', 0, '6', 0, '4', 0, '6', 0, '3', 0, '7', 0, '7', 0, '6', 0, \
    '}', 0, 0, 0, 0, 0

// Send the driver match and the interface GUID in a single descriptor set.
// Windows 8.1+ uses BOS. Keep the 0xEE path for legacy hosts.
UINT8C USB_BOSDescriptor[] =
{
    5, 0x0F, 33, 0, 1,
    28, 0x10, 0x05, 0,
    0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
    0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
    0, 0, 3, 6, MS_OS_20_LENGTH, 0, USB_MS_OS_REQUEST, 0,
};

UINT8C USB_MS_OS_20[] =
{
    10, 0, 0, 0, 0, 0, 3, 6, MS_OS_20_LENGTH, 0,
    8, 0, 1, 0, 0, 0, MS_OS_20_LENGTH - 10, 0, // First configuration
    8, 0, 2, 0, 0, 0, MS_OS_20_LENGTH - 18, 0, // DAP interface 0 only
    20, 0, 3, 0, 'W', 'I', 'N', 'U', 'S', 'B', 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    132, 0, 4, 0, 7, 0, 42, 0, MS_GUID_NAME,
    80, 0, MS_GUID_VALUE,
};

UINT8C USB_MS_OS_String[] =
{
    18, 0x03,
    'M', 0, 'S', 0, 'F', 0, 'T', 0, '1', 0, '0', 0, '0', 0,
    USB_MS_OS_REQUEST, 0,
};

UINT8C USB_MS_CompatId[] =
{
    40, 0, 0, 0,              // dwLength
    0x00, 0x01,               // bcdVersion 1.00
    0x04, 0x00,               // wIndex
    1, 0, 0, 0, 0, 0, 0, 0,  // One function section
    0, 1,                     // First interface and reserved byte
    'W', 'I', 'N', 'U', 'S', 'B', 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,  // Sub-compatible ID
    0, 0, 0, 0, 0, 0,
};

UINT8C USB_MS_ExtendedProperties[] =
{
    146, 0, 0, 0,            // dwLength
    0x00, 0x01,              // bcdVersion 1.00
    0x05, 0x00,              // wIndex
    1, 0,                    // One property
    136, 0, 0, 0,            // dwSize
    7, 0, 0, 0,              // REG_MULTI_SZ
    42, 0,                   // Property name length in bytes
    MS_GUID_NAME,
    80, 0, 0, 0,             // Property data length in bytes
    MS_GUID_VALUE,
};
#endif

/*******************************************************************************
* Function Name  : USBDeviceInit()
* Description    : USB设备模式配置,设备模式启动，收发端点配置，中断开启
* Input          : None
* Output         : None
* Return         : None
*******************************************************************************/
void USBDeviceInit()
{
    IE_USB = 0;
    USB_CTRL = bUC_RESET_SIE | bUC_CLR_ALL;
    USB_CTRL = 0x00;        // 先设定USB设备模式
    UDEV_CTRL = bUD_PD_DIS; // 禁止DP/DM下拉电阻
#ifndef Fullspeed
    UDEV_CTRL |= bUD_LOW_SPEED; //选择低速1.5M模式
    USB_CTRL |= bUC_LOW_SPEED;
#else
    UDEV_CTRL &= ~bUD_LOW_SPEED; //选择全速12M模式，默认方式
    USB_CTRL &= ~bUC_LOW_SPEED;
#endif

    UEP0_DMA = Ep0Buffer;                                      //端点0数据传输地址
    UEP4_1_MOD = bUEP4_TX_EN | bUEP1_TX_EN | bUEP1_RX_EN;
    UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
    UEP4_CTRL = UEP_R_RES_NAK | UEP_T_RES_NAK;
    UEP4_T_LEN = 0;

    UEP1_DMA = Ep1BufferO;
    UEP1_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK | UEP_R_RES_NAK;
    UEP1_T_LEN = 0;

    UEP2_DMA = Ep2BufferO;
    UEP3_DMA = Ep3BufferI;
    UEP2_3_MOD = bUEP3_TX_EN | bUEP2_RX_EN;
    UEP2_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK | UEP_R_RES_NAK;
    UEP3_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK | UEP_R_RES_NAK;
    UEP3_T_LEN = 0;

    UsbConfig = 0;
    SetupReq = 0xFF;
    SetupLen = 0;
    UEP0_T_LEN = 0;
    USB_DEV_AD = 0x00;
    USB_CTRL |= bUC_INT_BUSY | bUC_DMA_EN; // 启动USB设备及DMA，在中断期间中断标志未清除前自动返回NAK
    UDEV_CTRL |= bUD_PORT_EN;                              // 允许USB端口
    USB_INT_FG = 0xFF;                                     // 清中断标志
    USB_INT_EN = bUIE_SUSPEND | bUIE_TRANSFER | bUIE_BUS_RST;
    IE_USB = 1;
}
/*******************************************************************************
* Function Name  : DeviceInterrupt()
* Description    : CH559USB中断处理函数
*******************************************************************************/
void DeviceInterrupt(void) interrupt INT_NO_USB using 1 // USB中断服务程序,使用寄存器组1
{
    UINT8 len, status;
    if (UIF_TRANSFER && !UIF_BUS_RST) // USB传输完成标志
    {
        status = USB_INT_ST;
        switch (status & (MASK_UIS_TOKEN | MASK_UIS_ENDP))
        {
        case UIS_TOKEN_OUT | 2:
            len = USB_RX_LEN;
            if ((status & bUIS_TOG_OK) && len && len <= DAP_PACKET_SIZE)
            {
                if (Ep2BufferO[0] == ID_DAP_TransferAbort)
                {
                    DAP_TransferAbort = 1;
                }
                else if (DAP_NEXT_SLOT(Ep2Oi) != Ep2Oo)
                {
                    memcpy(&Ep2BufferO[Ep2Oi], Ep2BufferO, len);
                    if (len < DAP_PACKET_SIZE)
                        memset(&Ep2BufferO[Ep2Oi + len], 0, DAP_PACKET_SIZE - len);
                    Ep2Os[Ep2Oi >> 6] = len;
                    Ep2Oi = DAP_NEXT_SLOT(Ep2Oi);
#ifndef DAP_USE_HID_FW_V1
                    if (DAP_NEXT_SLOT(Ep2Oi) == Ep2Oo)
#endif
                        UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
                }
            }
            break;

        case UIS_TOKEN_IN | 3:
            if (Endp3Busy && !(status & bUIS_IS_NAK))
            {
                UEP3_CTRL = (UEP3_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_NAK;
                Ep3Io = DAP_NEXT_SLOT(Ep3Io);
                Endp3Busy = FALSE;
#ifdef DAP_USE_HID_FW_V1
                if ((UEP2_CTRL & MASK_UEP_R_RES) == UEP_R_RES_NAK)
                    UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
#endif
            }
            break;

        case UIS_TOKEN_IN | 1:
            UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_NAK;
            UART_USB_In_Complete();
            break;

        case UIS_TOKEN_OUT | 1:
            if (status & bUIS_TOG_OK)
                UART_Get_USB_Data(USB_RX_LEN);
            break;

        case UIS_TOKEN_SETUP | 0: // SETUP事务
            // A new SETUP cancels the previous control transfer.
            SetupReq = 0xFF;
            ep0_need_zlp = FALSE;
            len = USB_RX_LEN;
            if (len == (sizeof(USB_SETUP_REQ)))
            {
                SetupLen = UsbSetupBuf->wLengthL;
                if (UsbSetupBuf->wLengthH)
                    SetupLen = 0xFF; // 限制总长度
                len = 0;             // 默认为成功并且上传0长度
                SetupReq = UsbSetupBuf->bRequest;
                switch (UsbSetupBuf->bRequestType & USB_REQ_TYP_MASK)
                {
                case USB_REQ_TYP_STANDARD:
                    switch (SetupReq) //请求码
                    {
                    case USB_GET_DESCRIPTOR:
                        switch (UsbSetupBuf->wValueH)
                        {
                        case 1:               //设备描述符
                            pDescr = DevDesc; //把设备描述符送到要发送的缓冲区
                            len = sizeof(DevDesc);
                            break;
                        case 2:               //配置描述符
                            pDescr = CfgDesc; //把设备描述符送到要发送的缓冲区
                            len = sizeof(CfgDesc);
                            // printf("CfgDesc len:%d\r\n",(UINT16)len);
                            break;
#ifndef DAP_USE_HID_FW_V1
                        case 0x0F:
                            pDescr = USB_BOSDescriptor;
                            len = sizeof(USB_BOSDescriptor);
                            break;
#endif
                        case 3: // 字符串描述符
                            if (UsbSetupBuf->wValueL == USB_SERIAL_DESCRIPTOR_INDEX)
                            {
                                len = USB_BuildSerialNumber();
                                if (len > SetupLen)
                                    len = SetupLen;
                                SetupReq = USB_SERIAL_DESCRIPTOR_IN;
                            }
#ifndef DAP_USE_HID_FW_V1
                            else if (UsbSetupBuf->wValueL == USB_MS_OS_STRING_INDEX)
                            {
                                pDescr = USB_MS_OS_String;
                                len = sizeof(USB_MS_OS_String);
                            }
#endif
                            else if (UsbSetupBuf->wValueL < (sizeof(StringDescs)/sizeof(StringDescs[0])))
                            {
                                pDescr = (UINT8C *)(StringDescs[UsbSetupBuf->wValueL]);
                                len = pDescr[0];
                            }
                            else
                            {
                                len = 0xFF;	//不支持的类型
                            }
                            break;
#ifdef DAP_USE_HID_FW_V1
                        case 0x21:
                            pDescr = CfgDesc + 18; // Configuration + DAP interface
                            len = 9;
                            break;
                        case 0x22:
                            pDescr = HIDRepDesc;
                            len = sizeof(HIDRepDesc);
                            break;
#endif
                        default:
                            len = 0xff; //不支持的命令或者出错
                            break;
                        }
                        break;
                    case USB_SET_ADDRESS:
                        SetupLen = UsbSetupBuf->wValueL; //暂存USB设备地址
                        break;
                    case USB_GET_CONFIGURATION:
                        pDescr = (PUINT8)&UsbConfig;
                        len = 1;
                        break;
                    case USB_SET_CONFIGURATION:
                        if (UsbSetupBuf->wValueH || UsbSetupBuf->wValueL > 1)
                        {
                            len = 0xFF;
                            break;
                        }
                        UsbConfig = UsbSetupBuf->wValueL;
                        UEP1_T_LEN = 0;
                        UEP3_T_LEN = 0;
                        Endp3Busy = FALSE;
                        UEP2_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK | UEP_R_RES_NAK;
                        UEP3_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK | UEP_R_RES_NAK;
                        DAP_TransferAbort = 1;
                        DAP_Reset_Pending = TRUE;
                        UART_Reset_USB();
                        UEP1_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK |
                                    (UsbConfig ? UEP_R_RES_ACK : UEP_R_RES_NAK);
                        break;
                    case 0x0A: // GET_INTERFACE
                        pDescr = (PUINT8)&USB_STATUS;
                        len = 1;
                        break;
                    case 0x0B: // SET_INTERFACE
                        if (UsbSetupBuf->wValueL || UsbSetupBuf->wValueH)
                            len = 0xFF;
                        break;
                    case USB_CLEAR_FEATURE:                                                         // Clear Feature
                        if ((UsbSetupBuf->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP) // 端点
                        {
                            switch (UsbSetupBuf->wIndexL)
                            {
                            case 0x84:
                                UEP4_CTRL = UEP_T_RES_NAK | UEP_R_RES_NAK;
                                break;
                            case 0x83:
                                UEP3_CTRL = bUEP_AUTO_TOG | UEP_T_RES_NAK | UEP_R_RES_NAK;
                                Endp3Busy = FALSE;
                                break;
                            case 0x01:
                                UEP1_CTRL = (UEP1_CTRL & ~bUEP_R_TOG & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
                                break;
                            case 0x81:
                                UEP1_CTRL = (UEP1_CTRL & ~bUEP_T_TOG & ~MASK_UEP_T_RES) | UEP_T_RES_NAK;
                                UART_USB_In_Complete();
                                break;
                            case 0x02:
                                UEP2_CTRL &= ~bUEP_R_TOG;
                                if (!DAP_Reset_Pending && DAP_NEXT_SLOT(Ep2Oi) != Ep2Oo)
                                    UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
                                else
                                    UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
                                break;
                            default:
                                len = 0xFF; // 不支持的端点
                                break;
                            }
                        }
                        else
                        {
                            len = 0xFF; // 不是端点不支持
                        }
                        break;
                    case USB_SET_FEATURE:                               /* Set Feature */
                        if ((UsbSetupBuf->bRequestType & 0x1F) == 0x00) /* 设置设备 */
                        {
                            if ((((UINT16)UsbSetupBuf->wValueH << 8) | UsbSetupBuf->wValueL) == 0x01)
                            {
                                if (CfgDesc[7] & 0x20)
                                {
                                    /* 设置唤醒使能标志 */
                                }
                                else
                                {
                                    len = 0xFF; /* 操作失败 */
                                }
                            }
                            else
                            {
                                len = 0xFF; /* 操作失败 */
                            }
                        }
                        else if ((UsbSetupBuf->bRequestType & 0x1F) == 0x02) /* 设置端点 */
                        {
                            if ((((UINT16)UsbSetupBuf->wValueH << 8) | UsbSetupBuf->wValueL) == 0x00)
                            {
                                switch (((UINT16)UsbSetupBuf->wIndexH << 8) | UsbSetupBuf->wIndexL)
                                {
                                case 0x84:
                                    UEP4_CTRL = UEP_T_RES_STALL | UEP_R_RES_NAK;
                                    break;
                                case 0x83:
                                    UEP3_CTRL = (UEP3_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_STALL;
                                    break;
                                case 0x02:
                                    UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_STALL;
                                    break;
                                case 0x01:
                                    UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_STALL;
                                    break;
                                case 0x81:
                                    UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_STALL;
                                    break;
                                default:
                                    len = 0xFF; /* 操作失败 */
                                    break;
                                }
                            }
                            else
                            {
                                len = 0xFF; /* 操作失败 */
                            }
                        }
                        else
                        {
                            len = 0xFF; /* 操作失败 */
                        }
                        break;
                    case USB_GET_STATUS:
                        pDescr = (PUINT8)&USB_STATUS;
                        if (SetupLen >= 2)
                        {
                            len = 2;
                        }
                        else
                        {
                            len = SetupLen;
                        }
                        break;
                    default:
                        len = 0xff; //操作失败
                        break;
                    }

                    break;
                case USB_REQ_TYP_CLASS:
                    len = 0xFF;
                    if (UsbSetupBuf->wIndexH || UsbSetupBuf->wLengthH)
                        break;
#ifdef DAP_USE_HID_FW_V1
                    if (UsbSetupBuf->wIndexL == 0 && UsbSetupBuf->wValueL == 0)
                    {
                        if (UsbSetupBuf->bRequestType == 0x21 && SetupReq == 0x0A && !SetupLen)
                        {
                            HIDIdle = UsbSetupBuf->wValueH;
                            len = 0;
                        }
                        else if (UsbSetupBuf->bRequestType == 0xA1 && SetupReq == 0x02)
                        {
                            pDescr = &HIDIdle;
                            len = 1;
                        }
                        break;
                    }
#endif
                    if (UsbSetupBuf->wIndexL != CDC_CONTROL_INTERFACE)
                        break;
                    if (SetupReq == CDC_SET_LINE_CODING && UsbSetupBuf->bRequestType == 0x21 &&
                        SetupLen == sizeof(LineCoding))
                    {
                        SetupReq = CDC_LINE_CODING_OUT;
                        UEP0_T_LEN = 0;
                        UEP0_CTRL = bUEP_R_TOG | bUEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;
                        break;
                    }
                    if (SetupReq == CDC_GET_LINE_CODING && UsbSetupBuf->bRequestType == 0xA1)
                    {
                        pDescr = LineCoding;
                        len = sizeof(LineCoding);
                    }
                    else if (SetupReq == CDC_SET_CONTROL_LINE_STATE &&
                             UsbSetupBuf->bRequestType == 0x21 && SetupLen == 0)
                    {
                        len = 0;
                    }
                    break;
                case USB_REQ_TYP_VENDOR:
                    len = 0xFF;
#ifndef DAP_USE_HID_FW_V1
                    if (SetupReq == USB_MS_OS_REQUEST && !UsbSetupBuf->wValueL &&
                        !UsbSetupBuf->wValueH && !UsbSetupBuf->wIndexH)
                    {
                        if (UsbSetupBuf->bRequestType == 0xC0 && UsbSetupBuf->wIndexL == 0x07)
                        {
                            pDescr = USB_MS_OS_20;
                            len = sizeof(USB_MS_OS_20);
                        }
                        else if (UsbSetupBuf->bRequestType == 0xC0 && UsbSetupBuf->wIndexL == 0x04)
                        {
                            pDescr = USB_MS_CompatId;
                            len = sizeof(USB_MS_CompatId);
                        }
                        else if (UsbSetupBuf->bRequestType == 0xC1 && UsbSetupBuf->wIndexL == 0x05)
                        {
                            pDescr = USB_MS_ExtendedProperties;
                            len = sizeof(USB_MS_ExtendedProperties);
                        }
                        if (len != 0xFF)
                            SetupReq = USB_MS_OS_DESCRIPTOR_IN;
                    }
#endif
                    break;
                default:
                    len = 0xFF;
                    break;
                }
                if (len != 0 && len != 0xFF && SetupReq != USB_SERIAL_DESCRIPTOR_IN)
                {
                    if (SetupLen > len)
                    {
                        ep0_need_zlp = ((len % THIS_ENDP0_SIZE) == 0);
                        SetupLen = len; //限制总长度
                    }
                    len = SetupLen >= THIS_ENDP0_SIZE ? THIS_ENDP0_SIZE : SetupLen; //本次传输长度
                    memcpy(Ep0Buffer, pDescr, len);                                 //加载上传数据
                    SetupLen -= len;
                    pDescr += len;
                }
            }
            else
            {
                len = 0xff; //包长度错误
            }
            if (SetupReq == CDC_LINE_CODING_OUT)
                break;
            if (len == 0xff)
            {
                SetupReq = 0xFF;
                UEP0_CTRL = bUEP_R_TOG | bUEP_T_TOG | UEP_R_RES_STALL | UEP_T_RES_STALL; // STALL
            }
            else if (len <= THIS_ENDP0_SIZE) //上传数据或者状态阶段返回0长度包
            {
                UEP0_T_LEN = len;
                UEP0_CTRL = bUEP_R_TOG | bUEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK; //默认数据包是DATA1，返回应答ACK
            }
            else
            {
                UEP0_T_LEN = 0;                                                      //虽然尚未到状态阶段，但是提前预置上传0长度数据包以防主机提前进入状态阶段
                UEP0_CTRL = bUEP_R_TOG | bUEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK; //默认数据包是DATA1,返回应答ACK
            }
            break;
        case UIS_TOKEN_IN | 0: // endpoint0 IN
            if (status & bUIS_IS_NAK)
                break;
            switch (SetupReq)
            {
            case USB_GET_DESCRIPTOR:
            case USB_MS_OS_DESCRIPTOR_IN:
                if (!SetupLen && !ep0_need_zlp)
                {
                    // Data is complete. Only the DATA1 status OUT is expected.
                    UEP0_T_LEN = 0;
                    UEP0_CTRL = bUEP_R_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;
                    break;
                }
                len = SetupLen >= THIS_ENDP0_SIZE ? THIS_ENDP0_SIZE : SetupLen;
                if (len)
                {
                    memcpy(Ep0Buffer, pDescr, len);
                    SetupLen -= len;
                    pDescr += len;
                }
                else
                    ep0_need_zlp = FALSE;
                UEP0_T_LEN = len;
                UEP0_CTRL ^= bUEP_T_TOG;
                break;
            case USB_SET_ADDRESS:
                USB_DEV_AD = USB_DEV_AD & bUDA_GP_BIT | SetupLen;
                UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
                break;
            default:
                UEP0_T_LEN = 0; //状态阶段完成中断或者是强制上传0长度数据包结束控制传输
                UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
                break;
            }
            break;
        case UIS_TOKEN_OUT | 0:
            if (!(status & bUIS_TOG_OK))
                break;
            if (SetupReq == CDC_LINE_CODING_OUT)
            {
                SetupReq = 0xFF;
                UEP0_T_LEN = 0;
                if (USB_RX_LEN == sizeof(LineCoding) && UART_RequestLineCoding(Ep0Buffer))
                {
                    // Gate new OUT data until old bytes drain and the new format is active.
                    memcpy(pending_line_coding, Ep0Buffer, sizeof(LineCoding));
                    SetupReq = CDC_LINE_CODING_PENDING;
                    UEP0_CTRL = bUEP_T_TOG | UEP_R_RES_NAK | UEP_T_RES_NAK;
                    if ((UEP1_CTRL & MASK_UEP_R_RES) == UEP_R_RES_ACK)
                        UEP1_CTRL = (UEP1_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
                }
                else
                {
                    UEP0_CTRL = UEP_R_RES_STALL | UEP_T_RES_STALL;
                }
            }
            else if (!USB_RX_LEN)
            {
                SetupReq = 0xFF;
                SetupLen = 0;
                UEP0_T_LEN = 0;
                UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
            }
            break;
        default:
            break;
        }
        UIF_TRANSFER = 0; //写0清空中断
    }
    if (UIF_BUS_RST)
    {
        UIF_TRANSFER = 0;
        UsbConfig = 0;
        SetupReq = 0xFF;
        SetupLen = 0;
        ep0_need_zlp = FALSE;
        UEP0_T_LEN = 0;
        UEP4_T_LEN = 0;
        Endp3Busy = FALSE;
        UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
        UEP1_CTRL = bUEP_AUTO_TOG | UEP_R_RES_NAK | UEP_T_RES_NAK;
        UEP2_CTRL = bUEP_AUTO_TOG | UEP_R_RES_NAK | UEP_T_RES_NAK;
        UEP3_CTRL = bUEP_AUTO_TOG | UEP_R_RES_NAK | UEP_T_RES_NAK;
        UEP4_CTRL = UEP_R_RES_NAK | UEP_T_RES_NAK;
        UEP1_T_LEN = 0;
        UEP3_T_LEN = 0;
        USB_DEV_AD = 0;
        UART_Reset_USB();
        DAP_TransferAbort = 1;
        DAP_Reset_Pending = TRUE;
        UIF_BUS_RST = 0;
    }
    if (UIF_SUSPEND)
        UIF_SUSPEND = 0;
}

// Service CDC once per millisecond independently of the USB transfer interrupt.
#define CDC_T0_RELOAD (65536UL - FREQ_SYS / 12UL / 1000UL)

static void CDC_TimerInit(void)
{
    TR0 = 0;
    TMOD = (TMOD & 0xF0) | 0x01; // Timer 0, 16-bit internal clock
    T2MOD &= ~bT0_CLK;            // Timer 0 uses Fsys / 12
    TH0 = (UINT8)(CDC_T0_RELOAD >> 8);
    TL0 = (UINT8)CDC_T0_RELOAD;
    TF0 = 0;
    ET0 = 1;
    TR0 = 1;
}

static volatile UINT8 usb_check_due;
#define LED_BLINK_HALF_MS 50
#define LED_ACTIVITY_TIMEOUT_MS 75
static UINT8 led_activity_ms;
static UINT8 led_phase_ms;

void CDC_TimerInterrupt(void) interrupt INT_NO_TMR0 using 1
{
    TH0 = (UINT8)(CDC_T0_RELOAD >> 8);
    TL0 = (UINT8)CDC_T0_RELOAD;
    usb_check_due = 1;
    if (!UsbConfig || DAP_Reset_Pending)
    {
        DAP_LED_Activity = FALSE;
        led_activity_ms = 0;
    }
    else if (DAP_LED_Activity)
    {
        DAP_LED_Activity = FALSE;
        led_activity_ms = LED_ACTIVITY_TIMEOUT_MS;
    }
    else if (led_activity_ms)
    {
        led_activity_ms--;
    }

    if (led_activity_ms)
    {
        LED = (led_phase_ms >= LED_BLINK_HALF_MS);
        if (++led_phase_ms == 2 * LED_BLINK_HALF_MS)
            led_phase_ms = 0;
    }
    else
    {
        LED = 1;
        led_phase_ms = 0;
    }

    if (UsbConfig && !UIF_TRANSFER && !UIF_BUS_RST && U_SIE_FREE)
    {
        if (SetupReq == CDC_LINE_CODING_PENDING && UART_ApplyLineCoding())
        {
            memcpy(LineCoding, pending_line_coding, sizeof(LineCoding));
            SetupReq = 0xFF;
            UEP0_CTRL = bUEP_T_TOG | UEP_R_RES_NAK | UEP_T_RES_ACK;
        }
        UART_Send_USB_Data(SetupReq != CDC_LINE_CODING_PENDING);
    }
}

// Called with interrupts disabled. At 24 MHz a full count takes ~699 ms.
static void ProbeWatchdog(UINT8 enable)
{
    UINT8 cfg = GLOBAL_CFG & ~bWDOG_EN;
    if (enable)
        cfg |= bWDOG_EN;
    WDOG_COUNT = 0;
    SAFE_MOD = 0x55;
    SAFE_MOD = 0xAA;
    GLOBAL_CFG = cfg;
    SAFE_MOD = 0xFF;
}

#define USB_REQUIRED (bUC_DEV_PU_EN | bUC_INT_BUSY | bUC_DMA_EN)
static UINT8 usb_fault_ticks;

// Only the foreground can restart USB. Idle time is never a fault.
static void USB_CheckHealth(void)
{
    usb_check_due = 0;
    if ((USB_CTRL & USB_REQUIRED) != USB_REQUIRED)
    {
        if (++usb_fault_ticks < 32)
            return;
        usb_fault_ticks = 0;
        EA = 0;
        IE_USB = 0;
        USB_CTRL = 0;
        UsbConfig = 0;
        ep0_need_zlp = FALSE;
        Endp3Busy = FALSE;
        UART_Reset_USB();
        DAP_TransferAbort = 1;
        DAP_Reset_Pending = TRUE;
        EA = 1;
        mDelaymS(25);
        USBDeviceInit();
        USB_CTRL |= bUC_DEV_PU_EN;
        return;
    }
    usb_fault_ticks = 0;
#ifndef DAP_USE_HID_FW_V1
    EA = 0;
    if (UsbConfig && !DAP_Reset_Pending && !UIF_TRANSFER && !UIF_BUS_RST && U_SIE_FREE)
    {
        // Preserve HALT, data toggles, full-queue backpressure and unread IN data.
        if ((UEP2_CTRL & MASK_UEP_R_RES) == UEP_R_RES_NAK &&
            DAP_NEXT_SLOT(Ep2Oi) != Ep2Oo)
            UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
        if (Endp3Busy && Ep3Ii != Ep3Io &&
            (UEP3_CTRL & MASK_UEP_T_RES) == UEP_T_RES_NAK)
            Endp3Busy = FALSE; // Main reloads the same queued response.
    }
    EA = 1;
#endif
}

typedef void( *goISP)( void );
goISP ISP_ADDR=0x3800;	

void main(void)
{
    CfgFsys();
    mDelaymS(5);
    UART1Init();
    UART_Init();
    LED = 1;
    USBDeviceInit();
    CDC_TimerInit();
    P1_MOD_OC = P1_MOD_OC & ~(1 << 4);
    P1_DIR_PU = P1_DIR_PU | (1 << 4);
    P1_MOD_OC = P1_MOD_OC & ~(1 << 5);
    P1_DIR_PU = P1_DIR_PU | (1 << 5);

    EA = 0;
    ProbeWatchdog(1);
    EA = 1;
    USB_CTRL |= bUC_DEV_PU_EN; // Attach only after the USB ISR can handle a reset.
    while (1)
    {
        WDOG_COUNT = 0;
        if (usb_check_due)
            USB_CheckHealth();
        if (DAP_Reset_Pending)
        {
            DAP_ResetSession();
            EA = 0;
            Ep2Oi = Ep2Oo = Ep3Ii = Ep3Io = DAP_FIRST_SLOT;
            Endp3Busy = FALSE;
            DAP_Reset_Pending = FALSE;
            if (UsbConfig)
                UEP2_CTRL = (UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
            EA = 1;
        }

        if (UsbConfig)
        {
            DAP_Thread();
            if (!DAP_Reset_Pending && !Endp3Busy && Ep3Ii != Ep3Io)
            {
                // Prepare the fixed DMA slot while the IN endpoint is NAKing.
                memcpy(Ep3BufferI, &Ep3BufferI[Ep3Io], Ep3Is[Ep3Io >> 6]);
                EA = 0;
                if (!DAP_Reset_Pending && !UIF_TRANSFER && !UIF_BUS_RST && U_SIE_FREE &&
                    (UEP3_CTRL & MASK_UEP_T_RES) == UEP_T_RES_NAK)
                {
                    UEP3_T_LEN = Ep3Is[Ep3Io >> 6];
                    Endp3Busy = TRUE;
                    UEP3_CTRL = (UEP3_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_ACK;
                }
                EA = 1;
            }
        }

        if(CLOCK_CFG&bRST)//isp
        {
            EA = 0;
            ProbeWatchdog(0); // ISP owns the MCU from here.
            USB_CTRL=0;
            UDEV_CTRL=0x80;
            mDelaymS(10);			
            (ISP_ADDR)();
        }		     
    }
}


