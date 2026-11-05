//*****************************************************************************
//
// console_usb.c - Console as a USB CDC ACM device on the LaunchPad DEVICE
// port (PD4/PD5).
//
// Shows up as /dev/ttyACMx (VID 1cbe, PID 0002).  Line coding requested by
// the host is accepted and ignored; data moves at full-speed USB rate.
// Output only flows while the host holds DTR (i.e. has the port open), so a
// closed port never stalls the firmware.
//
//*****************************************************************************

#include "inc/hw_ints.h"
#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"
#include "driverlib/interrupt.h"
#include "driverlib/rom.h"
#include "driverlib/sysctl.h"
#include "driverlib/usb.h"
#include "usblib/usblib.h"
#include "usblib/usbcdc.h"
#include "usblib/usb-ids.h"
#include "usblib/device/usbdevice.h"
#include "usblib/device/usbdcdc.h"
#include "board.h"
#include "console.h"

#define USB_TX_SIZE         2048
#define USB_RX_SIZE         256

static volatile int g_bConfigured;
static volatile int g_bDTR;

//*****************************************************************************
//
// String descriptors.
//
//*****************************************************************************
static const unsigned char g_pLangDescriptor[] =
{
    4,
    USB_DTYPE_STRING,
    USBShort(USB_LANG_EN_US)
};

static const unsigned char g_pManufacturerString[] =
{
    2 + (6 * 2),
    USB_DTYPE_STRING,
    'b', 0, 'u', 0, 's', 0, 's', 0, 'p', 0, 'y', 0
};

static const unsigned char g_pProductString[] =
{
    2 + (17 * 2),
    USB_DTYPE_STRING,
    'I', 0, '2', 0, 'C', 0, '/', 0, 'S', 0, 'P', 0, 'I', 0, ' ', 0,
    'b', 0, 'u', 0, 's', 0, ' ', 0, 's', 0, 'n', 0, 'i', 0, 'f', 0,
    'f', 0
};

static const unsigned char g_pSerialNumberString[] =
{
    2 + (4 * 2),
    USB_DTYPE_STRING,
    '0', 0, '0', 0, '0', 0, '1', 0
};

static const unsigned char g_pControlInterfaceString[] =
{
    2 + (11 * 2),
    USB_DTYPE_STRING,
    'A', 0, 'C', 0, 'M', 0, ' ', 0, 'C', 0, 'o', 0, 'n', 0, 't', 0,
    'r', 0, 'o', 0, 'l', 0
};

static const unsigned char g_pConfigString[] =
{
    2 + (11 * 2),
    USB_DTYPE_STRING,
    'S', 0, 'e', 0, 'l', 0, 'f', 0, ' ', 0, 'p', 0, 'o', 0, 'w', 0,
    'e', 0, 'r', 0, 'd', 0
};

static const unsigned char * const g_pStringDescriptors[] =
{
    g_pLangDescriptor,
    g_pManufacturerString,
    g_pProductString,
    g_pSerialNumberString,
    g_pControlInterfaceString,
    g_pConfigString
};

#define NUM_STRING_DESCRIPTORS (sizeof(g_pStringDescriptors) /                \
                                sizeof(unsigned char *))

//*****************************************************************************
//
// CDC device and buffers.
//
//*****************************************************************************
static unsigned long ControlHandler(void *pvCBData, unsigned long ulEvent,
                                    unsigned long ulMsgValue, void *pvMsgData);
static unsigned long TxHandler(void *pvCBData, unsigned long ulEvent,
                               unsigned long ulMsgValue, void *pvMsgData);
static unsigned long RxHandler(void *pvCBData, unsigned long ulEvent,
                               unsigned long ulMsgValue, void *pvMsgData);

static tCDCSerInstance g_sCDCInstance;
extern const tUSBBuffer g_sTxBuffer;
extern const tUSBBuffer g_sRxBuffer;

static const tUSBDCDCDevice g_sCDCDevice =
{
    USB_VID_STELLARIS,
    USB_PID_SERIAL,
    0,
    USB_CONF_ATTR_SELF_PWR,
    ControlHandler,
    (void *)&g_sCDCDevice,
    USBBufferEventCallback,
    (void *)&g_sRxBuffer,
    USBBufferEventCallback,
    (void *)&g_sTxBuffer,
    g_pStringDescriptors,
    NUM_STRING_DESCRIPTORS,
    &g_sCDCInstance
};

static unsigned char g_pucRxData[USB_RX_SIZE];
static unsigned char g_pucRxWorkspace[USB_BUFFER_WORKSPACE_SIZE];
const tUSBBuffer g_sRxBuffer =
{
    false,                          // This is a receive buffer.
    RxHandler,
    (void *)&g_sCDCDevice,
    USBDCDCPacketRead,
    USBDCDCRxPacketAvailable,
    (void *)&g_sCDCDevice,
    g_pucRxData,
    USB_RX_SIZE,
    g_pucRxWorkspace
};

static unsigned char g_pucTxData[USB_TX_SIZE];
static unsigned char g_pucTxWorkspace[USB_BUFFER_WORKSPACE_SIZE];
const tUSBBuffer g_sTxBuffer =
{
    true,                           // This is a transmit buffer.
    TxHandler,
    (void *)&g_sCDCDevice,
    USBDCDCPacketWrite,
    USBDCDCTxPacketAvailable,
    (void *)&g_sCDCDevice,
    g_pucTxData,
    USB_TX_SIZE,
    g_pucTxWorkspace
};

//*****************************************************************************
//
// USB callbacks (run in the USB interrupt).
//
//*****************************************************************************
static unsigned long
ControlHandler(void *pvCBData, unsigned long ulEvent, unsigned long ulMsgValue,
               void *pvMsgData)
{
    tLineCoding *psLineCoding;

    switch(ulEvent)
    {
        case USB_EVENT_CONNECTED:
            g_bConfigured = 1;
            USBBufferFlush(&g_sTxBuffer);
            USBBufferFlush(&g_sRxBuffer);
            break;

        case USB_EVENT_DISCONNECTED:
            g_bConfigured = 0;
            g_bDTR = 0;
            break;

        case USBD_CDC_EVENT_GET_LINE_CODING:
            //
            // The baud rate is meaningless for a USB CDC device; report
            // something sensible to keep terminal programs happy.
            //
            psLineCoding = (tLineCoding *)pvMsgData;
            psLineCoding->ulRate = 115200;
            psLineCoding->ucDatabits = 8;
            psLineCoding->ucParity = USB_CDC_PARITY_NONE;
            psLineCoding->ucStop = USB_CDC_STOP_BITS_1;
            break;

        case USBD_CDC_EVENT_SET_CONTROL_LINE_STATE:
            g_bDTR = (ulMsgValue & USB_CDC_DTE_PRESENT) ? 1 : 0;
            break;

        default:
            //
            // SET_LINE_CODING, breaks, suspend/resume: nothing to do.
            //
            break;
    }
    return(0);
}

static unsigned long
TxHandler(void *pvCBData, unsigned long ulEvent, unsigned long ulMsgValue,
          void *pvMsgData)
{
    return(0);
}

static unsigned long
RxHandler(void *pvCBData, unsigned long ulEvent, unsigned long ulMsgValue,
          void *pvMsgData)
{
    //
    // Received data stays in the USB buffer until con_getc() reads it.
    //
    return(0);
}

//
// The vector table entry.  usblib's handler lives in an archive and would not
// be linked in over the weak default in startup_gcc.c, so call it from here.
//
void
USB0IntHandler(void)
{
    USB0DeviceIntHandler();
}

//*****************************************************************************
//
// Console API.
//
//*****************************************************************************
void
con_init(void)
{
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOD);
    ROM_GPIOPinTypeUSBAnalog(GPIO_PORTD_BASE, GPIO_PIN_4 | GPIO_PIN_5);

    USBBufferInit((tUSBBuffer *)&g_sTxBuffer);
    USBBufferInit((tUSBBuffer *)&g_sRxBuffer);
    USBStackModeSet(0, USB_MODE_DEVICE, 0);
    USBDCDCInit(0, (tUSBDCDCDevice *)&g_sCDCDevice);
    ROM_IntPrioritySet(INT_USB0, PRIO_CONSOLE);
}

int
con_ready(void)
{
    return(g_bConfigured && g_bDTR);
}

int
con_getc(void)
{
    unsigned char ucChar;

    if(USBBufferRead((tUSBBuffer *)&g_sRxBuffer, &ucChar, 1))
    {
        return(ucChar);
    }
    return(-1);
}

void
con_write(const char *pcData, uint32_t ulLen)
{
    uint32_t ulChunk;

    while(ulLen && con_ready())
    {
        ulChunk = USBBufferSpaceAvailable((tUSBBuffer *)&g_sTxBuffer);
        if(ulChunk > ulLen)
        {
            ulChunk = ulLen;
        }
        if(ulChunk)
        {
            ulChunk = USBBufferWrite((tUSBBuffer *)&g_sTxBuffer,
                                     (const unsigned char *)pcData, ulChunk);
            pcData += ulChunk;
            ulLen -= ulChunk;
        }
    }
}
