/*

Nintendont (Kernel) - Playing Gamecubes in Wii mode on a Wii U

Copyright (C) 2013  crediar
Copyright (C) 2014 - 2019 FIX94

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation version 2.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

*/
#include "HID.h"
#include "Config.h"
#include "hidmem.h"
#include "usb.h"
#include "HID_controllers.h"

#include <stdlib.h>
#include "ff_utf8.h"

#ifndef DEBUG_HID
#define dbgprintf(...)
#else
extern int dbgprintf( const char *fmt, ...);
#endif

static u8 *kb_input = (u8*)0x13026C60;

#define GetDeviceChange 1
#define GetDeviceParameters 3
#define AttachFinish 6
#define ResumeDevice 16
#define ControlMessage 18
#define InterruptMessage 19
#define BulkMessage 21

#define VID_NINTENDO      0x057E
#define PID_SWITCH_PRO    0x2009
#define PID_SWITCH2_PRO   0x2069
#define VID_MICROSOFT     0x045E

static s32 VenHandle = -1;
static u32 VenXboxID = 0;
static u8  VenXboxEpIn = 0;
static u8  VenXboxEpOut = 0;
static u16 VenXboxMaxPkt = 64;
static u8  VenXboxSeq = 1;
static u32 VenSw2InitID = 0;
static u8 *VenPacket = NULL;
static u8 *SwOutBuf = NULL;
static u8  SwRumbleCnt = 0;
static usb_device_entry VenDevices[32] ALIGNED(32);
static struct _usb_msg ven_read_irq_req ALIGNED(32);
static struct _usb_msg ven_write_irq_req ALIGNED(32);
static struct ipcmessage *venreadmsg = NULL, *venchangemsg = NULL, *venattachmsg = NULL;
static vu32 venread = 0, venchange = 0, venattach = 0, venattached = 0, venwaittimer = 0;

static void HIDSetupVirtualCtrl(u32 vid, u32 pid, u32 digital_lr)
{
	memset32(HID_CTRL, 0, sizeof(controller));
	HID_CTRL->VID = vid;
	HID_CTRL->PID = pid;
	HID_CTRL->Polltype = 1;
	HID_CTRL->DPAD = 0;
	HID_CTRL->DPADMask = 0;
	HID_CTRL->DigitalLR = digital_lr;
	HID_CTRL->MultiIn = 0;
	HID_CTRL->MultiInValue = 0;

	HID_CTRL->A.Offset = 0; HID_CTRL->A.Mask = 0x01;
	HID_CTRL->B.Offset = 0; HID_CTRL->B.Mask = 0x02;
	HID_CTRL->X.Offset = 0; HID_CTRL->X.Mask = 0x04;
	HID_CTRL->Y.Offset = 0; HID_CTRL->Y.Mask = 0x08;
	HID_CTRL->Z.Offset = 0; HID_CTRL->Z.Mask = 0x10;
	HID_CTRL->L.Offset = 0; HID_CTRL->L.Mask = 0x20;
	HID_CTRL->R.Offset = 0; HID_CTRL->R.Mask = 0x40;
	HID_CTRL->S.Offset = 0; HID_CTRL->S.Mask = 0x80;

	HID_CTRL->Up.Offset    = 1; HID_CTRL->Up.Mask    = 0x01;
	HID_CTRL->Down.Offset  = 1; HID_CTRL->Down.Mask  = 0x02;
	HID_CTRL->Left.Offset  = 1; HID_CTRL->Left.Mask  = 0x04;
	HID_CTRL->Right.Offset = 1; HID_CTRL->Right.Mask = 0x08;
	/* Keep Power disabled so single-button Minus/View never exits unexpectedly;
	 * standard R + Z + B + D-Down exit combo always works cleanly! */
	HID_CTRL->Power.Offset = 0; HID_CTRL->Power.Mask = 0x00;

	HID_CTRL->StickX.Offset  = 2; HID_CTRL->StickX.DeadZone  = 8; HID_CTRL->StickX.Radius  = 853;
	HID_CTRL->StickY.Offset  = 3; HID_CTRL->StickY.DeadZone  = 8; HID_CTRL->StickY.Radius  = 853;
	HID_CTRL->CStickX.Offset = 4; HID_CTRL->CStickX.DeadZone = 8; HID_CTRL->CStickX.Radius = 853;
	HID_CTRL->CStickY.Offset = 5; HID_CTRL->CStickY.DeadZone = 8; HID_CTRL->CStickY.Radius = 853;
	HID_CTRL->LAnalog = 6;
	HID_CTRL->RAnalog = 7;
	sync_after_write(HID_CTRL, sizeof(controller));

	u8 *hp = (u8*)HID_Packet;
	memset32(hp, 0, 32);
	hp[2] = 0x80; hp[3] = 0x80; hp[4] = 0x80; hp[5] = 0x80;
	sync_after_write(HID_Packet, 32);
}

static s32 VenInterruptMessage(u32 dev_id, u8 *Data, u32 Length, u8 Endpoint, s32 asyncqueue, struct ipcmessage *asyncmsg)
{
	u8 endpoint_dir = !!(Endpoint & USB_ENDPOINT_IN);
	struct _usb_msg *msg = endpoint_dir ? &ven_read_irq_req : &ven_write_irq_req;
	memset32(msg, 0, sizeof(struct _usb_msg));
	msg->fd = dev_id;
	msg->intr.rpData = Data;
	msg->intr.wLength = Length;
	msg->intr.bEndpoint = Endpoint;
	msg->vec[0].data = msg;
	msg->vec[0].len = 64;
	msg->vec[1].data = Data;
	msg->vec[1].len = Length;
	if (!endpoint_dir) sync_after_write(Data, (Length + 31) & ~31);
	if (asyncmsg != NULL)
		return IOS_IoctlvAsync(VenHandle, InterruptMessage, 2 - endpoint_dir, endpoint_dir, msg->vec, asyncqueue, asyncmsg);
	return IOS_Ioctlv(VenHandle, InterruptMessage, 2 - endpoint_dir, endpoint_dir, msg->vec);
}

static void HIDSwitchProInit(void);
static void HIDSwitchProRead(void);
static void HIDSwitchProRumble(u32 Enable);
static void HIDSwitch2ProRead(void);
static void VenOpen(void);
static void VenXboxOneRead(void);
static void VenXboxOneRumble(u32 Enable);

static const u8 ss_led_pattern[8] = {0x0, 0x02, 0x04, 0x08, 0x10, 0x12, 0x14, 0x18};

static s32 HIDHandle = -1;
static u32 PS3LedSet = 0;
static u32 ControllerID  = 0;
static u32 KeyboardID  = 0;
static u32 bEndpointAddressController = 0;
static u32 bEndpointAddressKeyboard = 0;
static u32 wMaxPacketSize = 0;
static u32 MemPacketSize = 0;
static u8 *Packet = (u8*)NULL;

static u32 RumbleType = 0;
static u32 RumbleEnabled = 0;
static u32 bEndpointAddressOut = 0;
static u8 *RawRumbleDataOn = NULL;
static u8 *RawRumbleDataOff = NULL;
static u32 RawRumbleDataLen = 0;
static u32 RumbleTransferLen = 0;
static u32 RumbleTransfers = 0;

static const unsigned char rawData[] =
{
	0x01, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xFF, 0x27, 0x10, 0x00, 0x32, 
	0xFF, 0x27, 0x10, 0x00, 0x32, 0xFF, 0x27, 0x10, 0x00, 0x32, 0xFF, 0x27, 0x10, 0x00, 0x32, 0x00, 
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
	0x00,
};

struct _usb_msg read_ctrl_req ALIGNED(32);
struct _usb_msg write_ctrl_req ALIGNED(32);
struct _usb_msg read_irq_req ALIGNED(32);
struct _usb_msg write_irq_req ALIGNED(32);

struct _usb_msg read_kb_ctrl_req ALIGNED(32);
struct _usb_msg write_kb_ctrl_req ALIGNED(32);
struct _usb_msg read_kb_irq_req ALIGNED(32);
struct _usb_msg write_kb_irq_req ALIGNED(32);

static u8 *ps3buf = (u8*)NULL;
static u8 *gcbuf = (u8*)NULL;
static u8 *kbbuf = (u8*)NULL;

typedef void (*HIDReadFunc)();
static HIDReadFunc HIDRead = NULL;

typedef void (*RumbleFunc)(u32 Enable);
RumbleFunc HIDRumble = NULL;

static usb_device_entry AttachedDevices[32] ALIGNED(32);

static struct ipcmessage *hidreadcontrollermsg = NULL, *hidreadkeyboardmsg = NULL, *hidchangemsg = NULL, *hidattachmsg = NULL;
static u32 HID_Thread = 0;
static u32 HID_Timer = 0;
static u8 *hidheap = NULL;
static s32 hidqueue = -1;
static vu32 hidread = 0, keyboardread = 0, hidchange = 0, hidattach = 0, hidattached = 0, hidwaittimer = 0;
static u32 HIDAlarm();
static s32 HIDInterruptMessage(u32 isKBreq, u8 *Data, u32 Length, u32 Endpoint, s32 asyncqueue, struct ipcmessage *asyncmsg);
static s32 HIDControlMessage(u32 isKBreq, u8 *Data, u32 Length, u32 RequestType, u32 Request, u32 Value, s32 asyncqueue, struct ipcmessage *asyncmsg);
extern char __hid_stack_addr, __hid_stack_size;

#define HID_STATUS 0x13003440
#define HID_CHANGE HID_STATUS+4
#define HID_CFG_SIZE HID_STATUS+8
#define HID_CFG_FILE 0x13003460

void HIDInit( void )
{
	HIDHandle = IOS_Open("/dev/usb/hid", 0 );
	if(HIDHandle < 0) return; //should never happen

	ps3buf = (u8*)malloca( 64, 32 );
	gcbuf = (u8*)malloca( 32,32 );
	kbbuf = (u8*)malloca( 32,32 );
	SwOutBuf = (u8*)malloca( 64, 32 );
	VenPacket = (u8*)malloca( 64, 32 );

	hidheap = (u8*)malloca(128,32);
	hidqueue = mqueue_create(hidheap, 8);
	hidreadcontrollermsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	hidreadkeyboardmsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	hidchangemsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	hidattachmsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	venreadmsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	venchangemsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	venattachmsg = (struct ipcmessage*)malloca(sizeof(struct ipcmessage), 32);
	HID_Thread = do_thread_create(HIDAlarm, ((u32*)&__hid_stack_addr), ((u32)(&__hid_stack_size)), 0x78);
	thread_continue(HID_Thread);

	hidattached = 0;
	hidwaittimer = 0;
	memset32(AttachedDevices, 0, sizeof(usb_device_entry)*32);
	IOS_IoctlAsync(HIDHandle, GetDeviceChange, NULL, 0, AttachedDevices, 0x180, hidqueue, hidchangemsg);

	VenHandle = USB_GetVenFd();
	if (VenHandle >= 0) {
		venattached = 0;
		venwaittimer = 0;
		memset32(VenDevices, 0, sizeof(usb_device_entry)*32);
		IOS_IoctlAsync(VenHandle, GetDeviceChange, NULL, 0, VenDevices, 0x180, hidqueue, venchangemsg);
	}

	memset32((void*)HID_STATUS, 0, 0x20);
	sync_after_write((void*)HID_STATUS, 0x20);

	mdelay(100);
	HID_Timer = read32(HW_TIMER);
}

s32 HIDOpen( u32 LoaderRequest )
{
	s32 ret = -1;
	dbgprintf("HIDOpen()\r\n");

	memset32((void*)HID_STATUS, 0, 0x20);
	sync_after_write((void*)HID_STATUS, 0x20);
	//BootStatusError(8, 1);
	u32 HIDControllerConnected = 0, HIDKeyboardConnected = 0;

	s32 *io_buffer = (s32*)malloca(0x20, 32);
	u8 *HIDHeap = (u8*)malloca(0x60,32);
	u32 i;
	u32 DeviceVID = 0, DevicePID = 0;
	for(i = 0; i < 32; ++i)
	{
		if(AttachedDevices[i].vid != 0)
		{
			u32 DeviceID = AttachedDevices[i].device_id;
			if(DeviceID == ControllerID)
			{
				HIDControllerConnected = true;
				continue;
			}
			if(DeviceID == KeyboardID)
			{
				HIDKeyboardConnected = true;
				continue;
			}
			DeviceVID = AttachedDevices[i].vid;
			DevicePID = AttachedDevices[i].pid;

			dbgprintf("HID:DeviceID:%u\r\n", DeviceID );
			dbgprintf("HID:VID:%04X PID:%04X\r\n", DeviceVID, DevicePID );

			memset32(io_buffer, 0, 0x20);
			io_buffer[0] = DeviceID;
			io_buffer[2] = 1; //resume device
			IOS_Ioctl(HIDHandle, ResumeDevice, io_buffer, 0x20, NULL, 0);

			memset32(HIDHeap, 0, 0x60);

			memset32(io_buffer, 0, 0x20);
			io_buffer[0] = DeviceID;
			io_buffer[2] = 0;
			IOS_Ioctl(HIDHandle, GetDeviceParameters, io_buffer, 0x20, HIDHeap, 0x60);

			//BootStatusError(8, 0);

			u32 Offset = 36;

			u32 DeviceDescLength    = *(vu8*)(HIDHeap+Offset);
			Offset += (DeviceDescLength+3)&(~3);

			u32 ConfigurationLength = *(vu8*)(HIDHeap+Offset);
			Offset += (ConfigurationLength+3)&(~3);

			u32 InterfaceDescLength = *(vu8*)(HIDHeap+Offset);

			u32 bInterfaceClass = *(vu8*)(HIDHeap+Offset+5);
			u32 bInterfaceSubClass = *(vu8*)(HIDHeap+Offset+6);
			u32 bInterfaceProtocol = *(vu8*)(HIDHeap+Offset+7);
			dbgprintf("HID:bInterfaceClass:%02X\r\n", bInterfaceClass );
			dbgprintf("HID:bInterfaceSubClass:%02X\r\n", bInterfaceSubClass );
			dbgprintf("HID:bInterfaceProtocol:%02X\r\n", bInterfaceProtocol );

			Offset += (InterfaceDescLength+3)&(~3);

			u32 EndpointDescLengthO = *(vu8*)(HIDHeap+Offset);

			u32 bEndpointAddress = *(vu8*)(HIDHeap+Offset+2);
			bEndpointAddressOut = 0;

			if( (bEndpointAddress & 0xF0) != 0x80 )
			{
				bEndpointAddressOut = bEndpointAddress;
				Offset += (EndpointDescLengthO+3)&(~3);
				bEndpointAddress = *(vu8*)(HIDHeap+Offset+2);
				wMaxPacketSize   = *(vu16*)(HIDHeap+Offset+4);
			}
			else
			{
				wMaxPacketSize   = *(vu16*)(HIDHeap+Offset+4);
				u32 nextOff = Offset + ((EndpointDescLengthO+3)&(~3));
				if (nextOff + 4 <= 0x60) {
					u8 ep2 = *(vu8*)(HIDHeap + nextOff + 2);
					if (ep2 != 0 && (ep2 & 0x80) == 0)
						bEndpointAddressOut = ep2;
				}
			}

			dbgprintf("HID:bEndpointAddress:%02X\r\n", bEndpointAddress );
			dbgprintf("HID:wMaxPacketSize  :%u\r\n", wMaxPacketSize );

			if(!HIDKeyboardConnected && 
				(bInterfaceClass == USB_CLASS_HID) &&
				(bInterfaceSubClass == USB_SUBCLASS_BOOT) &&
				(bInterfaceProtocol == USB_PROTOCOL_KEYBOARD))
			{
				dbgprintf("HID:Keyboard detected\r\n");
				memset32(&read_kb_ctrl_req, 0, sizeof(struct _usb_msg));
				memset32(&write_kb_ctrl_req, 0, sizeof(struct _usb_msg));
				memset32(&read_kb_irq_req, 0, sizeof(struct _usb_msg));
				memset32(&write_kb_irq_req, 0, sizeof(struct _usb_msg));
				KeyboardID = DeviceID;
				bEndpointAddressKeyboard = bEndpointAddress;
				HIDKeyboardConnected = 1;
				//set to boot protocol (0)
				HIDControlMessage(1, NULL, 0, USB_REQTYPE_INTERFACE_SET, USB_REQ_SETPROTOCOL, 0, 0, NULL);
				//start reading data
				HIDInterruptMessage(1, kbbuf, 8, bEndpointAddressKeyboard, hidqueue, hidreadkeyboardmsg);
				if(HIDControllerConnected)
					break;
			}
			else if(!HIDControllerConnected &&
				(bInterfaceProtocol != USB_PROTOCOL_KEYBOARD) &&
				(bInterfaceProtocol != USB_PROTOCOL_MOUSE))
			{
				memset32(&read_ctrl_req, 0, sizeof(struct _usb_msg));
				memset32(&write_ctrl_req, 0, sizeof(struct _usb_msg));
				memset32(&read_irq_req, 0, sizeof(struct _usb_msg));
				memset32(&write_irq_req, 0, sizeof(struct _usb_msg));

				memset32(ps3buf, 0, 64);
				memcpy(ps3buf, rawData, sizeof(rawData));

				memset32(gcbuf, 0, 32);
				gcbuf[0] = 0x13;

				HIDRead = NULL;
				HIDRumble = NULL;

				RumbleEnabled = 0;

				ControllerID = DeviceID;
				bEndpointAddressController = bEndpointAddress;

				if( DeviceVID == 0x054c && DevicePID == 0x0268 )
				{
					dbgprintf("HID:PS3 Dualshock Controller detected\r\n");
					MemPacketSize = SS_DATA_LEN;
					HIDPS3Init();
					RumbleEnabled = 1;
					HIDPS3SetRumble( 0, 0, 0, 0 );
				}
				else if( DeviceVID == 0x057e && DevicePID == 0x0337 )
					HIDGCInit();
				else if( DeviceVID == VID_NINTENDO && (DevicePID == PID_SWITCH_PRO || DevicePID == PID_SWITCH2_PRO) )
				{
					MemPacketSize = 64;
					wMaxPacketSize = 64;
					if(Packet != NULL) free(Packet);
					Packet = (u8*)malloca(64, 32);
					memset32(Packet, 0, 64);
					sync_after_write(Packet, 64);
					HIDSetupVirtualCtrl(DeviceVID, DevicePID, 1);
					if (DevicePID == PID_SWITCH_PRO) {
						HIDSwitchProInit();
						HIDRead = HIDSwitchProRead;
						HIDRumble = HIDSwitchProRumble;
						RumbleEnabled = 1;
					} else {
						HIDRead = HIDSwitch2ProRead;
						HIDRumble = NULL;
						RumbleEnabled = 0;
					}
					HIDControllerConnected = 1;
					if(HIDKeyboardConnected)
						break;
					continue;
				}

			//Load controller config
				char *Data = NULL;
				if(LoaderRequest)
				{
					dbgprintf("Sending controller.ini request\r\n");
					memset32((void*)HID_STATUS, 0, 0x20);
					write32(HID_CHANGE, DeviceVID);
					write32(HID_CFG_SIZE, DevicePID);
					sync_after_write((void*)HID_STATUS, 0x20);
					while(1)
					{
						sync_before_read((void*)HID_STATUS, 0x20);
						if(read32(HID_CHANGE) == 0) break;
						mdelay(10);
					}
					u32 cfgsize = read32(HID_CFG_SIZE);
					if(cfgsize == 0)
						dbgprintf("HID:No controller config found!\r\n");
					else
					{
						Data = malloc(cfgsize+1);
						if(Data)
						{
							sync_before_read((void*)HID_CFG_FILE, cfgsize);
							memcpy(Data, (void*)HID_CFG_FILE, cfgsize);
							Data[cfgsize] = 0x00;	//null terminate the file
						}
					}
				}
				else
				{
					FIL f;
					u32 read;
					char directory[28];
					_sprintf(directory, "/controllers/%04X_%04X.ini", DeviceVID, DevicePID);
					dbgprintf("Preferred controller.ini file: %s\r\n", directory);
					
					ret = f_open_char( &f, directory, FA_OPEN_EXISTING|FA_READ);
					if(ret != FR_OK)
						ret = f_open_char( &f, "/controller.ini", FA_OPEN_EXISTING|FA_READ);
					else
						dbgprintf("%s was used\r\n", directory);
					if(ret != FR_OK)
						ret = f_open_char(&f, "/controller.ini.ini", FA_OPEN_EXISTING | FA_READ); // too many people don't read the instructions for windows
					if(ret != FR_OK)
						dbgprintf("HID:Failed to open config file:%u\r\n", ret );
					else
					{
						Data = (char*)malloc( f.obj.objsize + 1 );
						if(Data)
						{
							f_read( &f, Data, f.obj.objsize, &read );
							Data[f.obj.objsize] = 0x00;	//null terminate the file
						}
						f_close(&f);
					}
				}
				if(Data != NULL) //initial check
				{
					HID_CTRL->VID = ConfigGetValue( Data, "VID", 0 );
					HID_CTRL->PID = ConfigGetValue( Data, "PID", 0 );

					if( DeviceVID != HID_CTRL->VID || DevicePID != HID_CTRL->PID )
					{
						dbgprintf("HID:Config does not match device VID/PID\r\n");
						dbgprintf("HID:Config VID:%04X PID:%04X\r\n", HID_CTRL->VID, HID_CTRL->PID );
						free(Data);
						Data = NULL;
					}
				}
				if(Data == NULL)
				{
					controller *c = NULL;
					u32 i;
					for(i = 0; i < sizeof(DefControllers) / sizeof(controller); ++i)
					{
						if(DefControllers[i].VID == DeviceVID && DefControllers[i].PID == DevicePID)
						{
							c = &DefControllers[i];
							dbgprintf("HID:Using Internal Controller Settings\r\n");
							break;
						}
					}
					if(c == NULL)
					{
						dbgprintf("HID:No Configs Found!\r\n");
						continue;
					}
					memcpy(HID_CTRL, c, sizeof(controller));
					for(i = 0; i < sizeof(DefRumble) / sizeof(rumble); ++i)
					{
						if(DefRumble[i].VID == DeviceVID && DefRumble[i].PID == DevicePID)
						{
							RawRumbleDataLen = DefRumble[i].RumbleDataLen;
							if(RawRumbleDataLen > 0)
							{
								dbgprintf("HID:Using Internal Rumble Settings\r\n");
								RumbleEnabled = 1;
								u32 DataAligned = (RawRumbleDataLen+31) & (~31);

								if(RawRumbleDataOn != NULL) free(RawRumbleDataOn);
								RawRumbleDataOn = (u8*)malloca(DataAligned, 32);
								memset32(RawRumbleDataOn, 0, DataAligned);
								memcpy(RawRumbleDataOn, DefRumble[i].RumbleDataOn, RawRumbleDataLen);

								if(RawRumbleDataOff != NULL) free(RawRumbleDataOff);
								RawRumbleDataOff = (u8*)malloca(DataAligned, 32);
								memset32(RawRumbleDataOff, 0, DataAligned);
								memcpy(RawRumbleDataOff, DefRumble[i].RumbleDataOff, RawRumbleDataLen);

								RumbleType = DefRumble[i].RumbleType;
								RumbleTransferLen = DefRumble[i].RumbleTransferLen;
								RumbleTransfers = DefRumble[i].RumbleTransfers;
							}
							break;
						}
					}
				}
				else
				{
					HID_CTRL->DPAD		= ConfigGetValue( Data, "DPAD", 0 );
					HID_CTRL->DigitalLR	= ConfigGetValue( Data, "DigitalLR", 0 );
					HID_CTRL->Polltype	= ConfigGetValue( Data, "Polltype", 0 );
					HID_CTRL->MultiIn	= ConfigGetValue( Data, "MultiIn", 0 );

					if( HID_CTRL->MultiIn )
					{
						HID_CTRL->MultiInValue= ConfigGetValue( Data, "MultiInValue", 0 );

						dbgprintf("HID:MultIn:%u\r\n", HID_CTRL->MultiIn );
						dbgprintf("HID:MultiInValue:%u\r\n", HID_CTRL->MultiInValue );
					}

					if( HID_CTRL->DPAD > 1 )
					{
						dbgprintf("HID: %u is an invalid DPAD value\r\n", HID_CTRL->DPAD );
						free(Data);
						continue;
					}

					HID_CTRL->Power.Offset	= ConfigGetValue( Data, "Power", 0 );
					HID_CTRL->Power.Mask	= ConfigGetValue( Data, "Power", 1 );

					HID_CTRL->A.Offset	= ConfigGetValue( Data, "A", 0 );
					HID_CTRL->A.Mask	= ConfigGetValue( Data, "A", 1 );

					HID_CTRL->B.Offset	= ConfigGetValue( Data, "B", 0 );
					HID_CTRL->B.Mask	= ConfigGetValue( Data, "B", 1 );

					HID_CTRL->X.Offset	= ConfigGetValue( Data, "X", 0 );
					HID_CTRL->X.Mask	= ConfigGetValue( Data, "X", 1 );

					HID_CTRL->Y.Offset	= ConfigGetValue( Data, "Y", 0 );
					HID_CTRL->Y.Mask	= ConfigGetValue( Data, "Y", 1 );

					HID_CTRL->ZL.Offset	= ConfigGetValue( Data, "ZL", 0 );
					HID_CTRL->ZL.Mask	= ConfigGetValue( Data, "ZL", 1 );

					HID_CTRL->Z.Offset	= ConfigGetValue( Data, "Z", 0 );
					HID_CTRL->Z.Mask	= ConfigGetValue( Data, "Z", 1 );

					HID_CTRL->L.Offset	= ConfigGetValue( Data, "L", 0 );
					HID_CTRL->L.Mask	= ConfigGetValue( Data, "L", 1 );

					HID_CTRL->R.Offset	= ConfigGetValue( Data, "R", 0 );
					HID_CTRL->R.Mask	= ConfigGetValue( Data, "R", 1 );

					HID_CTRL->S.Offset	= ConfigGetValue( Data, "S", 0 );
					HID_CTRL->S.Mask	= ConfigGetValue( Data, "S", 1 );

					HID_CTRL->Left.Offset	= ConfigGetValue( Data, "Left", 0 );
					HID_CTRL->Left.Mask		= ConfigGetValue( Data, "Left", 1 );

					HID_CTRL->Down.Offset	= ConfigGetValue( Data, "Down", 0 );
					HID_CTRL->Down.Mask		= ConfigGetValue( Data, "Down", 1 );

					HID_CTRL->Right.Offset	= ConfigGetValue( Data, "Right", 0 );
					HID_CTRL->Right.Mask	= ConfigGetValue( Data, "Right", 1 );

					HID_CTRL->Up.Offset		= ConfigGetValue( Data, "Up", 0 );
					HID_CTRL->Up.Mask		= ConfigGetValue( Data, "Up", 1 );

					if( HID_CTRL->DPAD )
					{
						HID_CTRL->RightUp.Offset	= ConfigGetValue( Data, "RightUp", 0 );
						HID_CTRL->RightUp.Mask		= ConfigGetValue( Data, "RightUp", 1 );

						HID_CTRL->DownRight.Offset	= ConfigGetValue( Data, "DownRight", 0 );
						HID_CTRL->DownRight.Mask	= ConfigGetValue( Data, "DownRight", 1 );

						HID_CTRL->DownLeft.Offset	= ConfigGetValue( Data, "DownLeft", 0 );
						HID_CTRL->DownLeft.Mask		= ConfigGetValue( Data, "DownLeft", 1 );

						HID_CTRL->UpLeft.Offset		= ConfigGetValue( Data, "UpLeft", 0 );
						HID_CTRL->UpLeft.Mask		= ConfigGetValue( Data, "UpLeft", 1 );
					}

					if( HID_CTRL->DPAD  &&	//DPAD == 1 and all offsets the same
						HID_CTRL->Left.Offset == HID_CTRL->Down.Offset &&
						HID_CTRL->Left.Offset == HID_CTRL->Right.Offset &&
						HID_CTRL->Left.Offset == HID_CTRL->Up.Offset &&
						HID_CTRL->Left.Offset == HID_CTRL->RightUp.Offset &&
						HID_CTRL->Left.Offset == HID_CTRL->DownRight.Offset &&
						HID_CTRL->Left.Offset == HID_CTRL->DownLeft.Offset &&
						HID_CTRL->Left.Offset == HID_CTRL->UpLeft.Offset )
					{
						HID_CTRL->DPADMask = HID_CTRL->Left.Mask | HID_CTRL->Down.Mask | HID_CTRL->Right.Mask | HID_CTRL->Up.Mask
							| HID_CTRL->RightUp.Mask | HID_CTRL->DownRight.Mask | HID_CTRL->DownLeft.Mask | HID_CTRL->UpLeft.Mask;	//mask is all the used bits ored togather
						if ((HID_CTRL->DPADMask & 0xF0) == 0)	//if hi nibble isnt used
							HID_CTRL->DPADMask = 0x0F;			//use all bits in low nibble
						if ((HID_CTRL->DPADMask & 0x0F) == 0)	//if low nibble isnt used
							HID_CTRL->DPADMask = 0xF0;			//use all bits in hi nibble
					}
					else
						HID_CTRL->DPADMask = 0xFFFF;	//check all the bits

					HID_CTRL->StickX.Offset		= ConfigGetValue( Data, "StickX", 0 );
					HID_CTRL->StickX.DeadZone	= ConfigGetValue( Data, "StickX", 1 );
					HID_CTRL->StickX.Radius		= ConfigGetDecValue( Data, "StickX", 2 );
					if (HID_CTRL->StickX.Radius == 0)
						HID_CTRL->StickX.Radius = 80;
					HID_CTRL->StickX.Radius = (u64)HID_CTRL->StickX.Radius * 1280 / (128 - HID_CTRL->StickX.DeadZone);	//adjust for DeadZone
				//		dbgprintf("HID:StickX:  Offset=%3X Deadzone=%3X Radius=%d\r\n", HID_CTRL->StickX.Offset, HID_CTRL->StickX.DeadZone, HID_CTRL->StickX.Radius);

					HID_CTRL->StickY.Offset		= ConfigGetValue( Data, "StickY", 0 );
					HID_CTRL->StickY.DeadZone	= ConfigGetValue( Data, "StickY", 1 );
					HID_CTRL->StickY.Radius		= ConfigGetDecValue( Data, "StickY", 2 );
					if (HID_CTRL->StickY.Radius == 0)
						HID_CTRL->StickY.Radius = 80;
					HID_CTRL->StickY.Radius = (u64)HID_CTRL->StickY.Radius * 1280 / (128 - HID_CTRL->StickY.DeadZone);	//adjust for DeadZone
				//		dbgprintf("HID:StickY:  Offset=%3X Deadzone=%3X Radius=%d\r\n", HID_CTRL->StickY.Offset, HID_CTRL->StickY.DeadZone, HID_CTRL->StickY.Radius);

					HID_CTRL->CStickX.Offset	= ConfigGetValue( Data, "CStickX", 0 );
					HID_CTRL->CStickX.DeadZone	= ConfigGetValue( Data, "CStickX", 1 );
					HID_CTRL->CStickX.Radius	= ConfigGetDecValue( Data, "CStickX", 2 );
					if (HID_CTRL->CStickX.Radius == 0)
						HID_CTRL->CStickX.Radius = 80;
					HID_CTRL->CStickX.Radius = (u64)HID_CTRL->CStickX.Radius * 1280 / (128 - HID_CTRL->CStickX.DeadZone);	//adjust for DeadZone
				//		dbgprintf("HID:CStickX: Offset=%3X Deadzone=%3X Radius=%d\r\n", HID_CTRL->CStickX.Offset, HID_CTRL->CStickX.DeadZone, HID_CTRL->CStickX.Radius);

					HID_CTRL->CStickY.Offset	= ConfigGetValue( Data, "CStickY", 0 );
					HID_CTRL->CStickY.DeadZone	= ConfigGetValue( Data, "CStickY", 1 );
					HID_CTRL->CStickY.Radius	= ConfigGetDecValue( Data, "CStickY", 2 );
					if (HID_CTRL->CStickY.Radius == 0)
						HID_CTRL->CStickY.Radius = 80;
					HID_CTRL->CStickY.Radius = (u64)HID_CTRL->CStickY.Radius * 1280 / (128 - HID_CTRL->CStickY.DeadZone);	//adjust for DeadZone
				//		dbgprintf("HID:CStickY: Offset=%3X Deadzone=%3X Radius=%d\r\n", HID_CTRL->CStickY.Offset, HID_CTRL->CStickY.DeadZone, HID_CTRL->CStickY.Radius);

					HID_CTRL->LAnalog	= ConfigGetValue( Data, "LAnalog", 0 );
					HID_CTRL->RAnalog	= ConfigGetValue( Data, "RAnalog", 0 );

					if(ConfigGetValue( Data, "Rumble", 0 ))
					{
						RawRumbleDataLen = ConfigGetValue( Data, "RumbleDataLen", 0 );
						if(RawRumbleDataLen > 0)
						{
							RumbleEnabled = 1;
							u32 DataAligned = (RawRumbleDataLen+31) & (~31);

							if(RawRumbleDataOn != NULL) free(RawRumbleDataOn);
							RawRumbleDataOn = (u8*)malloca(DataAligned, 32);
							memset32(RawRumbleDataOn, 0, DataAligned);
							ConfigGetValue( Data, "RumbleDataOn", 3 );

							if(RawRumbleDataOff != NULL) free(RawRumbleDataOff);
							RawRumbleDataOff = (u8*)malloca(DataAligned, 32);
							memset32(RawRumbleDataOff, 0, DataAligned);
							ConfigGetValue( Data, "RumbleDataOff", 4 );

							RumbleType = ConfigGetValue( Data, "RumbleType", 0 );
							RumbleTransferLen = ConfigGetValue( Data, "RumbleTransferLen", 0 );
							RumbleTransfers = ConfigGetValue( Data, "RumbleTransfers", 0 );
						}
					}
					free(Data);

					dbgprintf("HID:Config file for VID:%04X PID:%04X loaded\r\n", HID_CTRL->VID, HID_CTRL->PID );
				}

				if( HID_CTRL->Polltype == 0 )
					MemPacketSize = 128;
				else if (HID_CTRL->MultiIn == 4)
					MemPacketSize = 128;
				else
					MemPacketSize = wMaxPacketSize;

				if(Packet != NULL) free(Packet);
				Packet = (u8*)malloca(MemPacketSize, 32);
				memset32(Packet, 0, MemPacketSize);
				sync_after_write(Packet, MemPacketSize);

				memset32(HID_Packet, 0, MemPacketSize);
				sync_after_write(HID_Packet, MemPacketSize);

				bool Polltype = HID_CTRL->Polltype;
				if(HID_CTRL->Polltype)
					HIDRead = HIDIRQRead;
				else
					HIDRead = HIDPS3Read;

				if((HID_CTRL->VID == 0x057E) && (HID_CTRL->PID == 0x0337))
				{
					HIDRumble = HIDGCRumble;
					RumbleEnabled = true;
				}
				else if(RumbleEnabled)
				{
					if(Polltype)
					{
						if(RumbleType)
							HIDRumble = HIDIRQRumble;
						else
							HIDRumble = HIDCTRLRumble;
					}
					else
						HIDRumble = HIDPS3Rumble;
				}

				HIDControllerConnected = 1;
				if(HIDKeyboardConnected)
					break;
			}
		}
	}
	free(io_buffer);
	free(HIDHeap);

	hidread = 0;
	if( !HIDControllerConnected )
	{
		dbgprintf("HID:No controller connected!\r\n");
		ControllerID = 0;
		if (VenXboxID != 0) {
			/* Keep Xbox One / Series controller active on /dev/usb/ven */
			write32(HID_STATUS, 1);
			sync_after_write((void*)HID_STATUS, 0x20);
		}
	}
	else //(re)start reading
	{
		memset32((void*)HID_STATUS, 0, 0x20);
		write32(HID_STATUS, 1);
		sync_after_write((void*)HID_STATUS, 0x20);
		if(HID_CTRL->Polltype)
			HIDInterruptMessage(0, Packet, wMaxPacketSize, bEndpointAddressController, hidqueue, hidreadcontrollermsg);
		else
		{
			HIDControlMessage(0, Packet, SS_DATA_LEN, USB_REQTYPE_INTERFACE_GET,
				USB_REQ_GETREPORT, (USB_REPTYPE_INPUT<<8) | 0x1, hidqueue, hidreadcontrollermsg);
		}
	}

	keyboardread = 0;
	if( !HIDKeyboardConnected )
	{
		dbgprintf("HID:No keyboard connected!\r\n");
		KeyboardID = 0;
		memset(kb_input, 0, 8);
		sync_after_write(kb_input, 0x20);
	}
	else //(re)start reading
		HIDInterruptMessage(1, kbbuf, 8, bEndpointAddressKeyboard, hidqueue, hidreadkeyboardmsg);
	
	return 0;
}

void HIDClose()
{
	IOS_Close(HIDHandle);
	HIDHandle = -1;
}

static u32 HIDAlarm()
{
	struct ipcmessage *msg = NULL;
	while(1)
	{
		mqueue_recv(hidqueue, &msg, 0);
		mqueue_ack(msg, 0);
		if(msg == hidreadcontrollermsg)
			hidread = 1;
		else if(msg == hidreadkeyboardmsg)
			keyboardread = 1;
		else if(msg == hidchangemsg)
			hidchange = 1;
		else if(msg == hidattachmsg)
			hidattach = 1;
		else if(msg == venreadmsg)
			venread = 1;
		else if(msg == venchangemsg)
			venchange = 1;
		else if(msg == venattachmsg)
			venattach = 1;
	}
	return 0;
}

static s32 HIDControlMessage(u32 isKBreq, u8 *Data, u32 Length, u32 RequestType, u32 Request, u32 Value, s32 asyncqueue, struct ipcmessage *asyncmsg)
{
	u8 request_dir = !!(RequestType & USB_CTRLTYPE_DIR_DEVICE2HOST);

	struct _usb_msg *msg;
	if(isKBreq)
	{
		msg = request_dir ? &read_kb_ctrl_req : &write_kb_ctrl_req;
		msg->fd = KeyboardID;
	}
	else
	{
		msg = request_dir ? &read_ctrl_req : &write_ctrl_req;
		msg->fd = ControllerID;
	}

	msg->ctrl.bmRequestType = RequestType;
	msg->ctrl.bmRequest = Request;
	msg->ctrl.wValue = Value;
	msg->ctrl.wIndex = 0;
	msg->ctrl.wLength = Length;
	msg->ctrl.rpData = Data;

	msg->vec[0].data = msg;
	msg->vec[0].len = 64;
	msg->vec[1].data = Data;
	msg->vec[1].len = Length;

	if(asyncmsg != NULL)
		return IOS_IoctlvAsync(HIDHandle, ControlMessage, 2-request_dir, request_dir, msg->vec, asyncqueue, asyncmsg);
	return IOS_Ioctlv(HIDHandle, ControlMessage, 2-request_dir, request_dir, msg->vec);
}

static s32 HIDInterruptMessage(u32 isKBreq, u8 *Data, u32 Length, u32 Endpoint, s32 asyncqueue, struct ipcmessage *asyncmsg)
{
	u8 endpoint_dir = !!(Endpoint & USB_ENDPOINT_IN);

	struct _usb_msg *msg;
	if(isKBreq)
	{
		msg = endpoint_dir ? &read_kb_irq_req : &write_kb_irq_req;
		msg->fd = KeyboardID;
	}
	else
	{
		msg = endpoint_dir ? &read_irq_req : &write_irq_req;
		msg->fd = ControllerID;
	}
	msg->hid_intr_dir = !endpoint_dir;

	msg->vec[0].data = msg;
	msg->vec[0].len = 64;
	msg->vec[1].data = Data;
	msg->vec[1].len = Length;

	if(asyncmsg != NULL)
		return IOS_IoctlvAsync(HIDHandle, InterruptMessage, 2-endpoint_dir, endpoint_dir, msg->vec, asyncqueue, asyncmsg);
	return IOS_Ioctlv(HIDHandle, InterruptMessage, 2-endpoint_dir, endpoint_dir, msg->vec);
}
void HIDGCInit()
{
	// Needed for some adapters clone
	HIDControlMessage(0, NULL, 0, USB_REQTYPE_INTERFACE_SET, USB_REQ_SETPROTOCOL, 1, 0, NULL);

	s32 ret = HIDInterruptMessage(0, gcbuf, 1, bEndpointAddressOut, 0, NULL);
	if( ret < 0 )
	{
		dbgprintf("HID:HIDGCInit:IOS_Ioctl( %u, %u, %u, %u, %u):%d\r\n", HIDHandle, 2, 32, 0, 0, ret );
		BootStatusError(-8, -7);
		mdelay(4000);
		Shutdown();
	}
}
void HIDPS3Init()
{
	u8 *buf = (u8*)malloca( 0x20, 32 );
	memset32( buf, 0, 0x20 );
	s32 ret = HIDControlMessage(0, buf, 17, USB_REQTYPE_INTERFACE_GET,
			USB_REQ_GETREPORT, (USB_REPTYPE_FEATURE<<8) | 0xf2, 0, NULL);
	if( ret < 0 )
	{
		dbgprintf("HID:HIDPS3Init:IOS_Ioctl( %u, %u, %u, %u, %u):%d\r\n", HIDHandle, 2, 32, 0, 0, ret );
		BootStatusError(-8, -6);
		mdelay(4000);
		Shutdown();
	}
	free(buf);
}
void HIDPS3SetLED( u8 led )
{
	ps3buf[10] = ss_led_pattern[led];
	sync_after_write(ps3buf, 64);

	s32 ret = HIDInterruptMessage(0, ps3buf, sizeof(rawData), 0x02, 0, NULL);
	if( ret < 0 ) 
		dbgprintf("ES:IOS_Ioctl():%d\r\n", ret );
}
void HIDPS3SetRumble( u8 duration_right, u8 power_right, u8 duration_left, u8 power_left)
{
	ps3buf[3] = power_left;
	ps3buf[5] = power_right;
	sync_after_write(ps3buf, 64);

	s32 ret = HIDInterruptMessage(0, ps3buf, sizeof(rawData), 0x02, 0, NULL);
	if( ret < 0 )
		dbgprintf("ES:IOS_Ioctl():%d\r\n", ret );
}

vu32 HIDRumbleCurrent = 0, HIDRumbleLast = 0;
vu32 MotorCommand = 0x13003020;
void HIDPS3Read()
{
	if( !PS3LedSet && Packet[4] )
	{
		HIDPS3SetLED(1);
		PS3LedSet = 1;
	}
	memcpy(HID_Packet, Packet, SS_DATA_LEN);
	sync_after_write(HID_Packet, SS_DATA_LEN);

	HIDControlMessage(0, Packet, SS_DATA_LEN, USB_REQTYPE_INTERFACE_GET,
			USB_REQ_GETREPORT, (USB_REPTYPE_INPUT<<8) | 0x1, hidqueue, hidreadcontrollermsg);
}
void HIDGCRumble(u32 input)
{
	gcbuf[0] = 0x11;
	gcbuf[1] = input & 1;
	gcbuf[2] = (input >> 1) & 1;
	gcbuf[3] = (input >> 2) & 1;
	gcbuf[4] = (input >> 3) & 1;

	HIDInterruptMessage(0, gcbuf, 5, bEndpointAddressOut, 0, NULL);
}

void HIDIRQRumble(u32 Enable)
{
	u8 *buf = (Enable == 1) ? RawRumbleDataOn : RawRumbleDataOff;
	u32 i = 0;
irqrumblerepeat:
	HIDInterruptMessage(0, buf, RumbleTransferLen, bEndpointAddressOut, 0, NULL);
	i++;
	if(i < RumbleTransfers)
	{
		buf += RumbleTransferLen;
		goto irqrumblerepeat;
	}
}

void HIDCTRLRumble(u32 Enable)
{
	u8 *buf = (Enable == 1) ? RawRumbleDataOn : RawRumbleDataOff;
	u32 i = 0;
ctrlrumblerepeat:
	i++;
	HIDControlMessage(0, buf, RumbleTransferLen, USB_REQTYPE_INTERFACE_SET,
			USB_REQ_SETREPORT, (USB_REPTYPE_OUTPUT<<8) | 0x1, 0, NULL);
	if(i < RumbleTransfers)
	{
		buf += RumbleTransferLen;
		goto ctrlrumblerepeat;
	}
}

void HIDIRQRead()
{
	u8 controllerNumber;

	switch( HID_CTRL->MultiIn )
	{
		default:
		case 0:	// MultiIn disabled
		case 3: // multiple controllers from a single adapter all controllers in 1 message
			break;
		case 1:	// match single controller filter on the first byte
			if (Packet[0] != HID_CTRL->MultiInValue)
				goto dohidirqread;
			break;
		case 2: // multiple controllers from a single adapter first byte contains controller number
			if ((Packet[0] < HID_CTRL->MultiInValue) || (Packet[0] > NIN_CFG_MAXPAD))
				goto dohidirqread;
			break;
		case 4:	// Multiple controllers from a single adapter, under seperate packets, to be merged into a single HID_Packet.
				// The first byte of each packet contains the controller number; the first pad is assumed to have index 1.
				// MultiInValue is used to set the number of pads (from 1 to 4). E.g. a basic PS2 splitter would have 2.
				// When the packets are merged to the single HID_Packet, they will be aligned on 32 byte boundaries. 
				// The wMaxPacketSize for each split packet must therefore be 32 bytes or less for this to work.

			controllerNumber = Packet[0];

			// Unwanted packet => try again
			if ((controllerNumber < 1) || (controllerNumber > HID_CTRL->MultiInValue))
				goto dohidirqread;
			
			// Wanted packet => merge it in on its 32 byte boundary
			memcpy(HID_Packet + (32 * (controllerNumber-1)), Packet, wMaxPacketSize);

			// Final packet => sync all the packets
			if (controllerNumber == HID_CTRL->MultiInValue)
				sync_after_write(HID_Packet, 128);
			
			goto dohidirqread;
			break;
	}
	memcpy(HID_Packet, Packet, wMaxPacketSize);
	sync_after_write(HID_Packet, wMaxPacketSize);
dohidirqread:
	HIDInterruptMessage(0, Packet, wMaxPacketSize, bEndpointAddressController, hidqueue, hidreadcontrollermsg);
}

void HIDPS3Rumble( u32 Enable )
{
	switch( Enable )
	{
		case 0:	// stop
		case 2:	// hard stop
			HIDPS3SetRumble( 0, 0, 0, 0 );
		break;
		case 1: // start
			HIDPS3SetRumble( 0, 0xFF, 0, 1 );
		break;
	}
}

u32 ConfigGetValue( char *Data, const char *EntryName, u32 Entry )
{
	char entryname[128];
	_sprintf( entryname, "\n%s=", EntryName );

	char *str = strstr( Data, entryname );
	if( str == (char*)NULL )
	{
		dbgprintf("Entry:\"%s\" not found!\r\n", EntryName );
		return 0;
	}

	str += strlen(entryname); // Skip '='

	char *strEnd = strchr( str, 0x0A );
	u32 ret = 0;
	u32 i;

	switch (Entry)
	{
		case 0:
			ret = strtoul(str, NULL, 16);
			break;

		case 1:
			str = strstr( str, "," );
			if( str == (char*)NULL || str > strEnd )
			{
				dbgprintf("No \",\" found in entry.\r\n");
				break;
			}

			str++; //Skip ,

			ret = strtoul(str, NULL, 16);
			break;

		case 2:
			str = strstr( str, "," );
			if( str == (char*)NULL || str > strEnd )
			{
				dbgprintf("No \",\" found in entry.\r\n");
				break;
			}

			str++; //Skip the first ,

			str = strstr( str, "," );
			if( str == (char*)NULL || str > strEnd )
			{
				dbgprintf("No \",\" found in entry.\r\n");
				break;
			}

			str++; //Skip the second ,

			ret = strtoul(str, NULL, 16);
			break;

		case 3:
			for(i = 0; i < RawRumbleDataLen; ++i)
			{
				RawRumbleDataOn[i] = strtoul(str, NULL, 16);
				str = strstr( str, "," )+1;
			}
			break;

		case 4:
			for(i = 0; i < RawRumbleDataLen; ++i)
			{
				RawRumbleDataOff[i] = strtoul(str, NULL, 16);
				str = strstr( str, "," )+1;
			}
			break;

		default:
			break;
	}

	return ret;
}

u32 ConfigGetDecValue( char *Data, const char *EntryName, u32 Entry )
{
	char entryname[128];
	_sprintf( entryname, "\n%s=", EntryName );

	char *str = strstr( Data, entryname );
	if( str == (char*)NULL )
	{
		dbgprintf("Entry:\"%s\" not found!\r\n", EntryName );
		return 0;
	}

	str += strlen(entryname); // Skip '='

	char *strEnd = strchr( str, 0x0A );
	u32 ret = 0;

	switch (Entry)
	{
		case 0:
			ret = strtoul(str, NULL, 10);
			break;

		case 1:
			str = strstr( str, "," );
			if( str == (char*)NULL || str > strEnd )
			{
				dbgprintf("No \",\" found in entry.\r\n");
				break;
			}

			str++; //Skip ,

			ret = strtoul(str, NULL, 10);
			break;

		case 2:
			str = strstr( str, "," );
			if( str == (char*)NULL  || str > strEnd )
			{
				dbgprintf("No \",\" found in entry.\r\n");
				break;
			}

			str++; //Skip the first ,

			str = strstr( str, "," );
			if( str == (char*)NULL  || str > strEnd )
			{
				dbgprintf("No \",\" found in entry.\r\n");
				break;
			}

			str++; //Skip the second ,

			ret = strtoul(str, NULL, 10);
			break;

		default:
			break;
	}

	return ret;
}

static void HIDSwitchProInit(void)
{
	static const u8 cmd_handshake[2] = { 0x80, 0x02 };
	static const u8 cmd_notimeout[2] = { 0x80, 0x04 };
	static const u8 cmd_fullmode[12] = {
		0x01, 0x00, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, 0x03, 0x30
	};
	static const u8 cmd_led1[12] = {
		0x01, 0x01, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, 0x30, 0x01
	};
	u8 ep_out = bEndpointAddressOut ? (u8)bEndpointAddressOut : 0x01;
	u8 ep_in  = bEndpointAddressController ? (u8)bEndpointAddressController : 0x81;

	memset32(SwOutBuf, 0, 64);
	memcpy(SwOutBuf, cmd_handshake, 2);
	sync_after_write(SwOutBuf, 32);
	HIDInterruptMessage(0, SwOutBuf, 2, ep_out, 0, NULL);
	HIDInterruptMessage(0, Packet, 64, ep_in, 0, NULL);
	mdelay(20);

	memset32(SwOutBuf, 0, 64);
	memcpy(SwOutBuf, cmd_notimeout, 2);
	sync_after_write(SwOutBuf, 32);
	HIDInterruptMessage(0, SwOutBuf, 2, ep_out, 0, NULL);
	HIDInterruptMessage(0, Packet, 64, ep_in, 0, NULL);
	mdelay(20);

	memset32(SwOutBuf, 0, 64);
	memcpy(SwOutBuf, cmd_fullmode, 12);
	sync_after_write(SwOutBuf, 32);
	HIDInterruptMessage(0, SwOutBuf, 12, ep_out, 0, NULL);
	HIDInterruptMessage(0, Packet, 64, ep_in, 0, NULL);
	mdelay(20);

	memset32(SwOutBuf, 0, 64);
	memcpy(SwOutBuf, cmd_led1, 12);
	sync_after_write(SwOutBuf, 32);
	HIDInterruptMessage(0, SwOutBuf, 12, ep_out, 0, NULL);
	HIDInterruptMessage(0, Packet, 64, ep_in, 0, NULL);
	mdelay(10);
}

static void HIDSwitchProRumble(u32 Enable)
{
	u8 ep_out = bEndpointAddressOut ? (u8)bEndpointAddressOut : 0x01;
	memset32(SwOutBuf, 0, 64);
	SwOutBuf[0] = 0x10;
	SwOutBuf[1] = (SwRumbleCnt++) & 0x0F;
	if (Enable == 1) {
		SwOutBuf[2] = 0x28; SwOutBuf[3] = 0x88; SwOutBuf[4] = 0x60; SwOutBuf[5] = 0x61;
		SwOutBuf[6] = 0x28; SwOutBuf[7] = 0x88; SwOutBuf[8] = 0x60; SwOutBuf[9] = 0x61;
	} else {
		SwOutBuf[2] = 0x00; SwOutBuf[3] = 0x01; SwOutBuf[4] = 0x40; SwOutBuf[5] = 0x40;
		SwOutBuf[6] = 0x00; SwOutBuf[7] = 0x01; SwOutBuf[8] = 0x40; SwOutBuf[9] = 0x40;
	}
	sync_after_write(SwOutBuf, 32);
	HIDInterruptMessage(0, SwOutBuf, 10, ep_out, 0, NULL);
}

static void HIDSwitchProRead(void)
{
	sync_before_read(Packet, 64);
	if (Packet[0] == 0x30 || Packet[0] == 0x21 || Packet[0] == 0x31) {
		u8 b0 = 0, b1 = 0;
		u8 br = Packet[3], bs = Packet[4], bl = Packet[5];
		if (br & 0x08) b0 |= 0x01; /* A */
		if (br & 0x04) b0 |= 0x02; /* B */
		if (br & 0x02) b0 |= 0x04; /* X */
		if (br & 0x01) b0 |= 0x08; /* Y */
		if (br & 0x40) b0 |= 0x10; /* R -> Z */
		if (bl & 0x80) b0 |= 0x20; /* ZL -> L */
		if (br & 0x80) b0 |= 0x40; /* ZR -> R */
		if (bs & 0x02) b0 |= 0x80; /* Plus -> Start */

		if (bl & 0x02) b1 |= 0x01; /* Up */
		if (bl & 0x01) b1 |= 0x02; /* Down */
		if (bl & 0x08) b1 |= 0x04; /* Left */
		if (bl & 0x04) b1 |= 0x08; /* Right */
		if (bs & 0x11) b1 |= 0x10; /* Home or Minus -> Power */

		u32 lx = Packet[6] | ((Packet[7] & 0x0F) << 8);
		u32 ly = (Packet[7] >> 4) | (Packet[8] << 4);
		u32 rx = Packet[9] | ((Packet[10] & 0x0F) << 8);
		u32 ry = (Packet[10] >> 4) | (Packet[11] << 4);

		u8 *hp = (u8*)HID_Packet;
		hp[0] = b0;
		hp[1] = b1;
		hp[2] = (u8)(lx >> 4);
		hp[3] = (u8)(255 - (ly >> 4));
		hp[4] = (u8)(rx >> 4);
		hp[5] = (u8)(255 - (ry >> 4));
		hp[6] = (b0 & 0x20) ? 0xFF : 0x00;
		hp[7] = (b0 & 0x40) ? 0xFF : 0x00;
		sync_after_write(HID_Packet, 32);
	}
	HIDInterruptMessage(0, Packet, 64, bEndpointAddressController, hidqueue, hidreadcontrollermsg);
}

static void HIDSwitch2ProRead(void)
{
	sync_before_read(Packet, 64);
	u8 b0 = 0, b1 = 0;
	u32 lx = 2048, ly = 2048, rx = 2048, ry = 2048;
	int valid = 0;

	if (Packet[0] == 0x09) {
		/* Switch 2 Pro native report (SDL_GAMEPAD_SWITCH2_REPORT_PRO) */
		u8 d3 = Packet[3], d4 = Packet[4], d5 = Packet[5];
		if (d3 & 0x02) b0 |= 0x01; /* A */
		if (d3 & 0x01) b0 |= 0x02; /* B */
		if (d3 & 0x08) b0 |= 0x04; /* X */
		if (d3 & 0x04) b0 |= 0x08; /* Y */
		if (d3 & 0x10) b0 |= 0x10; /* R -> Z */
		if (d4 & 0x20) b0 |= 0x20; /* ZL -> L */
		if (d3 & 0x20) b0 |= 0x40; /* ZR -> R */
		if (d3 & 0x40) b0 |= 0x80; /* Plus -> Start */

		if (d4 & 0x08) b1 |= 0x01; /* Up */
		if (d4 & 0x01) b1 |= 0x02; /* Down */
		if (d4 & 0x04) b1 |= 0x04; /* Left */
		if (d4 & 0x02) b1 |= 0x08; /* Right */
		if ((d5 & 0x01) || (d4 & 0x40)) b1 |= 0x10; /* Home or Minus -> Power */

		lx = Packet[6] | ((Packet[7] & 0x0F) << 8);
		ly = (Packet[7] >> 4) | (Packet[8] << 4);
		rx = Packet[9] | ((Packet[10] & 0x0F) << 8);
		ry = (Packet[10] >> 4) | (Packet[11] << 4);
		valid = 1;
	} else if (Packet[0] == 0x05) {
		/* Switch 2 Unified report (SDL_GAMEPAD_SWITCH2_REPORT_UNIFIED) */
		u8 d5 = Packet[5], d6 = Packet[6], d7 = Packet[7];
		if (d5 & 0x08) b0 |= 0x01; /* A */
		if (d5 & 0x04) b0 |= 0x02; /* B */
		if (d5 & 0x02) b0 |= 0x04; /* X */
		if (d5 & 0x01) b0 |= 0x08; /* Y */
		if (d5 & 0x40) b0 |= 0x10; /* R -> Z */
		if (d7 & 0x80) b0 |= 0x20; /* ZL -> L */
		if (d5 & 0x80) b0 |= 0x40; /* ZR -> R */
		if (d6 & 0x02) b0 |= 0x80; /* Plus -> Start */

		if (d7 & 0x02) b1 |= 0x01; /* Up */
		if (d7 & 0x01) b1 |= 0x02; /* Down */
		if (d7 & 0x08) b1 |= 0x04; /* Left */
		if (d7 & 0x04) b1 |= 0x08; /* Right */
		if (d6 & 0x11) b1 |= 0x10; /* Home or Minus -> Power */

		lx = Packet[11] | ((Packet[12] & 0x0F) << 8);
		ly = (Packet[12] >> 4) | (Packet[13] << 4);
		rx = Packet[14] | ((Packet[15] & 0x0F) << 8);
		ry = (Packet[15] >> 4) | (Packet[16] << 4);
		valid = 1;
	}

	if (valid) {
		u8 *hp = (u8*)HID_Packet;
		hp[0] = b0;
		hp[1] = b1;
		hp[2] = (u8)(lx >> 4);
		hp[3] = (u8)(255 - (ly >> 4));
		hp[4] = (u8)(rx >> 4);
		hp[5] = (u8)(255 - (ry >> 4));
		hp[6] = (b0 & 0x20) ? 0xFF : 0x00;
		hp[7] = (b0 & 0x40) ? 0xFF : 0x00;
		sync_after_write(HID_Packet, 32);
	}
	HIDInterruptMessage(0, Packet, 64, bEndpointAddressController, hidqueue, hidreadcontrollermsg);
}

static void VenXboxOnePowerOn(u32 dev_id, u8 ep_out)
{
	static const u8 gip_on[5] = { 0x05, 0x20, 0x00, 0x01, 0x00 };
	memset32(SwOutBuf, 0, 32);
	memcpy(SwOutBuf, gip_on, 5);
	VenInterruptMessage(dev_id, SwOutBuf, 5, ep_out, 0, NULL);
}

static void VenXboxOneRumble(u32 Enable)
{
	if (VenXboxID == 0 || VenXboxEpOut == 0) return;
	memset32(SwOutBuf, 0, 32);
	SwOutBuf[0] = 0x09;
	SwOutBuf[1] = 0x00;
	SwOutBuf[2] = (VenXboxSeq++) | 1;
	SwOutBuf[3] = 0x09;
	SwOutBuf[4] = 0x00;
	SwOutBuf[5] = 0x0F;
	SwOutBuf[6] = 0x00;
	SwOutBuf[7] = 0x00;
	SwOutBuf[8] = (Enable == 1) ? 0x50 : 0x00;
	SwOutBuf[9] = (Enable == 1) ? 0x50 : 0x00;
	SwOutBuf[10] = 0xFF;
	SwOutBuf[11] = 0x00;
	SwOutBuf[12] = 0xEB;
	VenInterruptMessage(VenXboxID, SwOutBuf, 13, VenXboxEpOut, 0, NULL);
}

static void VenXboxOneRead(void)
{
	if (VenXboxID == 0) return;
	sync_before_read(VenPacket, 64);
	if (VenPacket[0] == 0x02 && VenXboxEpOut != 0) {
		/* GIP Announce: re-send Power On */
		VenXboxOnePowerOn(VenXboxID, VenXboxEpOut);
	} else if (VenPacket[0] == 0x20 && ControllerID == 0) {
		u8 b0 = 0, b1 = 0;
		u8 d4 = VenPacket[4], d5 = VenPacket[5];
		if (d4 & 0x10) b0 |= 0x01; /* A */
		if (d4 & 0x20) b0 |= 0x02; /* B */
		if (d4 & 0x40) b0 |= 0x04; /* X */
		if (d4 & 0x80) b0 |= 0x08; /* Y */
		if (d5 & 0x20) b0 |= 0x10; /* RB -> Z */
		if (d4 & 0x04) b0 |= 0x80; /* Menu -> Start */

		if (d5 & 0x01) b1 |= 0x01; /* Up */
		if (d5 & 0x02) b1 |= 0x02; /* Down */
		if (d5 & 0x04) b1 |= 0x04; /* Left */
		if (d5 & 0x08) b1 |= 0x08; /* Right */
		if (d4 & 0x08) b1 |= 0x10; /* View -> Power */

		u16 lt = (u16)(VenPacket[6] | (VenPacket[7] << 8));
		u16 rt = (u16)(VenPacket[8] | (VenPacket[9] << 8));
		if (lt > 1023) lt = 1023;
		if (rt > 1023) rt = 1023;
		if (lt > 820) b0 |= 0x20; /* L click */
		if (rt > 820) b0 |= 0x40; /* R click */

		s16 lx = (s16)(VenPacket[10] | (VenPacket[11] << 8));
		s16 ly = (s16)(VenPacket[12] | (VenPacket[13] << 8));
		s16 rx = (s16)(VenPacket[14] | (VenPacket[15] << 8));
		s16 ry = (s16)(VenPacket[16] | (VenPacket[17] << 8));

		u8 *hp = (u8*)HID_Packet;
		hp[0] = b0;
		hp[1] = b1;
		hp[2] = (u8)(((s32)lx + 32768) >> 8);
		hp[3] = (u8)((32767 - (s32)ly) >> 8);
		hp[4] = (u8)(((s32)rx + 32768) >> 8);
		hp[5] = (u8)((32767 - (s32)ry) >> 8);
		hp[6] = (u8)(lt >> 2);
		hp[7] = (u8)(rt >> 2);
		sync_after_write(HID_Packet, 32);
	}
	VenInterruptMessage(VenXboxID, VenPacket, VenXboxMaxPkt, VenXboxEpIn, hidqueue, venreadmsg);
}

static void VenOpen(void)
{
	if (VenHandle < 0) return;
	s32 *io_buffer = (s32*)malloca(0x20, 32);
	u8 *vheap = (u8*)malloca(0x60, 32);
	if (!io_buffer || !vheap) {
		if (io_buffer) free(io_buffer);
		if (vheap) free(vheap);
		return;
	}

	u32 xbox_still = 0;
	u32 sw2_still = 0;
	u32 i;
	for (i = 0; i < 32; ++i) {
		if (VenDevices[i].vid == 0) continue;
		u32 dev_id = VenDevices[i].device_id;
		u16 vid = VenDevices[i].vid;
		u16 pid = VenDevices[i].pid;

		if (dev_id == VenXboxID) { xbox_still = 1; continue; }
		if (dev_id == VenSw2InitID) { sw2_still = 1; continue; }

		/* Only inspect Nintendo Switch 2 Pro (Interface 1 bulk) or Microsoft/GIP controllers!
		 * Never touch USB Mass Storage (class 0x08) drives. */
		if (vid != VID_NINTENDO && vid != VID_MICROSOFT) continue;

		memset32(io_buffer, 0, 0x20);
		io_buffer[0] = dev_id;
		io_buffer[2] = 1;
		IOS_Ioctl(VenHandle, ResumeDevice, io_buffer, 0x20, NULL, 0);

		memset32(vheap, 0, 0x60);
		memset32(io_buffer, 0, 0x20);
		io_buffer[0] = dev_id;
		io_buffer[2] = 0;
		IOS_Ioctl(VenHandle, GetDeviceParameters, io_buffer, 0x20, vheap, 0x60);

		u32 off = 36;
		u32 dev_len = *(vu8*)(vheap + off); off += (dev_len + 3) & (~3);
		u32 cfg_len = *(vu8*)(vheap + off); off += (cfg_len + 3) & (~3);
		u32 ifc_len = *(vu8*)(vheap + off);
		u8  bClass    = *(vu8*)(vheap + off + 5);
		u8  bSubClass = *(vu8*)(vheap + off + 6);
		u8  bProto    = *(vu8*)(vheap + off + 7);
		u8  bNumEp    = *(vu8*)(vheap + off + 4);
		if (bClass == 0x08) continue; /* NEVER touch USB Mass Storage! */

		off += (ifc_len + 3) & (~3);
		u8 ep_in = 0, ep_out = 0;
		u16 ep_in_sz = 64;
		u32 e;
		for (e = 0; e < bNumEp && off + 7 <= 0x60; ++e) {
			u8 elen = *(vu8*)(vheap + off);
			u8 eaddr = *(vu8*)(vheap + off + 2);
			u16 emax = *(vu16*)(vheap + off + 4);
			if (eaddr & 0x80) {
				if (!ep_in) { ep_in = eaddr; ep_in_sz = emax ? emax : 64; }
			} else {
				if (!ep_out) { ep_out = eaddr; }
			}
			if (elen == 0) break;
			off += (elen + 3) & (~3);
		}

		/* 1) Switch 2 Pro Interface 1 Bulk Init */
		if (vid == VID_NINTENDO && pid == PID_SWITCH2_PRO && ep_out != 0) {
			static const u8 sw2_fmt[12] = {
				0x03, 0x91, 0x00, 0x0a, 0x00, 0x04, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00
			};
			static const u8 sw2_start[16] = {
				0x03, 0x91, 0x00, 0x0d, 0x00, 0x08, 0x00, 0x00,
				0x01, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
			};
			static const u8 sw2_led1[16] = {
				0x09, 0x91, 0x00, 0x07, 0x00, 0x08, 0x00, 0x00,
				0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
			};
			memset32(SwOutBuf, 0, 64); memcpy(SwOutBuf, sw2_fmt, 12);
			sync_after_write(SwOutBuf, 32);
			USB_WriteBlkMsg(dev_id, ep_out, 12, SwOutBuf);
			if (ep_in) USB_ReadBlkMsg(dev_id, ep_in, 64, VenPacket);
			mdelay(20);
			memset32(SwOutBuf, 0, 64); memcpy(SwOutBuf, sw2_start, 16);
			sync_after_write(SwOutBuf, 32);
			USB_WriteBlkMsg(dev_id, ep_out, 16, SwOutBuf);
			if (ep_in) USB_ReadBlkMsg(dev_id, ep_in, 64, VenPacket);
			mdelay(20);
			memset32(SwOutBuf, 0, 64); memcpy(SwOutBuf, sw2_led1, 16);
			sync_after_write(SwOutBuf, 32);
			USB_WriteBlkMsg(dev_id, ep_out, 16, SwOutBuf);
			if (ep_in) USB_ReadBlkMsg(dev_id, ep_in, 64, VenPacket);
			mdelay(10);
			VenSw2InitID = dev_id;
			sw2_still = 1;
		}
		/* 2) Xbox One / Series X|S GIP Controller */
		else if (bClass == 0xFF && bSubClass == 0x47 && bProto == 0xD0 && ep_in != 0 && ep_out != 0 && !xbox_still) {
			VenXboxID = dev_id;
			VenXboxEpIn = ep_in;
			VenXboxEpOut = ep_out;
			VenXboxMaxPkt = (ep_in_sz > 64) ? 64 : ep_in_sz;
			xbox_still = 1;

			VenXboxOnePowerOn(VenXboxID, VenXboxEpOut);
			mdelay(20);

			if (ControllerID == 0) {
				HIDSetupVirtualCtrl(vid, pid, 0);
				HIDRumble = VenXboxOneRumble;
				RumbleEnabled = 1;
				memset32((void*)HID_STATUS, 0, 0x20);
				write32(HID_STATUS, 1);
				sync_after_write((void*)HID_STATUS, 0x20);
			}
			memset32(VenPacket, 0, 64);
			sync_after_write(VenPacket, 64);
			VenInterruptMessage(VenXboxID, VenPacket, VenXboxMaxPkt, VenXboxEpIn, hidqueue, venreadmsg);
		}
	}

	if (!sw2_still) VenSw2InitID = 0;
	if (!xbox_still) {
		VenXboxID = 0;
		VenXboxEpIn = 0;
		VenXboxEpOut = 0;
		venread = 0;
		if (ControllerID == 0) {
			memset32((void*)HID_STATUS, 0, 0x20);
			sync_after_write((void*)HID_STATUS, 0x20);
		}
	}

	free(io_buffer);
	free(vheap);
}

static void KeyboardRead()
{
	memcpy(kb_input, kbbuf, 8);
	sync_after_write(kb_input, 0x20);
	HIDInterruptMessage(1, kbbuf, 8, bEndpointAddressKeyboard, hidqueue, hidreadkeyboardmsg);
}

void HIDUpdateRegisters(u32 LoaderRequest)
{
	if(TimerDiffTicks(HID_Timer) > 3800)	// about 500 times a second
	{
		if(hidchange == 1)
		{
			hidattached = 0;
			//wait half a second for devices to
			//actually attach properly
			if(hidwaittimer < 120)
				hidwaittimer++;
			else
			{
				hidchange = 0;
				hidwaittimer = 0;
				//If you dont do that it wont update anymore
				IOS_IoctlAsync(HIDHandle, AttachFinish, NULL, 0, NULL, 0, hidqueue, hidattachmsg);
			}
		}
		if(hidattach == 1)
		{
			hidattach = 0;
			hidattached = 1;
			HIDOpen(LoaderRequest);
			memset32(AttachedDevices, 0, sizeof(usb_device_entry)*32);
			IOS_IoctlAsync(HIDHandle, GetDeviceChange, NULL, 0, AttachedDevices, 0x180, hidqueue, hidchangemsg);
		}
		if(hidattached)
		{
			if(hidread == 1)
			{
				hidread = 0;
				if(HIDRead) HIDRead();
			}
			if(keyboardread == 1)
			{
				keyboardread = 0;
				KeyboardRead();
			}
		}
		if (VenHandle >= 0) {
			if (venchange == 1) {
				venattached = 0;
				if (venwaittimer < 120)
					venwaittimer++;
				else {
					venchange = 0;
					venwaittimer = 0;
					IOS_IoctlAsync(VenHandle, AttachFinish, NULL, 0, NULL, 0, hidqueue, venattachmsg);
				}
			}
			if (venattach == 1) {
				venattach = 0;
				venattached = 1;
				VenOpen();
				memset32(VenDevices, 0, sizeof(usb_device_entry)*32);
				IOS_IoctlAsync(VenHandle, GetDeviceChange, NULL, 0, VenDevices, 0x180, hidqueue, venchangemsg);
			}
			if (venattached && venread == 1) {
				venread = 0;
				VenXboxOneRead();
			}
		}
		if ((hidattached || venattached) && RumbleEnabled)
		{
			HIDRumbleCurrent = read32(MotorCommand);
			if( HIDRumbleLast != HIDRumbleCurrent )
			{
				if(HIDRumble) HIDRumble( HIDRumbleCurrent );
				HIDRumbleLast = HIDRumbleCurrent;
			}
		}
                 // crashes wiivc with hid controllers connected
		//HID_Timer = read32(HW_TIMER);
	}
}
