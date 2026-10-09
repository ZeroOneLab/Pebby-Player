/**
  ******************************************************************************
  * @file    usb_desc.c
  * @author  MCD Application Team
  * @version V4.1.0
  * @date    26-May-2017
  * @brief   Descriptors for USB Composite Device (MSC + CDC)
  ******************************************************************************
  * @attention
  *
  * <h2><center>&copy; Copyright (c) 2017 STMicroelectronics International N.V. 
  * All rights reserved.</center></h2>
  *
  * Redistribution and use in source and binary forms, with or without 
  * modification, are permitted, provided that the following conditions are met:
  *
  * 1. Redistribution of source code must retain the above copyright notice, 
  *    this list of conditions and the following disclaimer.
  * 2. Redistributions in binary form must reproduce the above copyright notice,
  *    this list of conditions and the following disclaimer in the documentation
  *    and/or other materials provided with the distribution.
  * 3. Neither the name of STMicroelectronics nor the names of other 
  *    contributors to this software may be used to endorse or promote products 
  *    derived from this software without specific written permission.
  * 4. This software, including modifications and/or derivative works of this 
  *    software, must execute solely and exclusively on microcontroller or
  *    microprocessor devices manufactured by or for STMicroelectronics.
  * 5. Redistribution and use of this software other than as permitted under 
  *    this license is void and will automatically terminate your rights under 
  *    this license. 
  *
  * THIS SOFTWARE IS PROVIDED BY STMICROELECTRONICS AND CONTRIBUTORS "AS IS" 
  * AND ANY EXPRESS, IMPLIED OR STATUTORY WARRANTIES, INCLUDING, BUT NOT 
  * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A 
  * PARTICULAR PURPOSE AND NON-INFRINGEMENT OF THIRD PARTY INTELLECTUAL PROPERTY
  * RIGHTS ARE DISCLAIMED TO THE FULLEST EXTENT PERMITTED BY LAW. IN NO EVENT 
  * SHALL STMICROELECTRONICS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
  * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
  * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, 
  * OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF 
  * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING 
  * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
  * EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
  *
  ******************************************************************************
  */


/* Includes ------------------------------------------------------------------*/
#include "usb_desc.h"

const uint8_t MASS_DeviceDescriptor[MASS_SIZ_DEVICE_DESC] =
  {
    0x12,   /* bLength  */
    0x01,   /* bDescriptorType */
    0x00,   /* bcdUSB, version 2.00 */
    0x02,
#if APP_USB_VCP_EN && APP_USB_MSC_EN
    0xEF,   /* bDeviceClass : Miscellaneous Device Class（IAD 复合设备） */
    0x02,   /* bDeviceSubClass */
    0x01,   /* bDeviceProtocol */
#else
    0x00,   /* bDeviceClass : each interface define the device class */
    0x00,   /* bDeviceSubClass */
    0x00,   /* bDeviceProtocol */
#endif
    0x40,   /* bMaxPacketSize0 0x40 = 64 */
    0x83,   /* idVendor     (0483) */
    0x04,
    0x20,   /* idProduct */
    0x57,
    0x00,   /* bcdDevice 2.00*/
    0x02,
    1,              /* index of string Manufacturer  */
    /**/
    2,              /* index of string descriptor of product*/
    /* */
    3,              /* */
    /* */
    /* */
    0x01    /*bNumConfigurations */
  };
const uint8_t MASS_ConfigDescriptor[MASS_SIZ_CONFIG_DESC] =
  {

    0x09,   /* bLength: Configuration Descriptor size */
    0x02,   /* bDescriptorType: Configuration */
    MASS_SIZ_CONFIG_DESC,

    0x00,
#if APP_USB_VCP_EN && APP_USB_MSC_EN
    0x03,   /* bNumInterfaces: 3 (CDC comm + CDC data + MSC) */
#elif APP_USB_VCP_EN
    0x02,   /* bNumInterfaces: 2 (CDC comm + CDC data) */
#elif APP_USB_MSC_EN
    0x01,   /* bNumInterfaces: 1 (MSC) */
#else
    0x00,   /* bNumInterfaces: 0 */
#endif
    0x01,   /* bConfigurationValue: */
    /*      Configuration value */
    0x00,   /* iConfiguration: */
    /*      Index of string descriptor */
    /*      describing the configuration */
    0xC0,   /* bmAttributes: */
    /*      Self powered */
    0x32,   /* MaxPower 100 mA */

#if APP_USB_VCP_EN
    /************ Interface Association: CDC（通信接口 0 + 数据接口 1） ************/
    /* 72 */
    0x08,   /* bLength */
    0x0B,   /* bDescriptorType: Interface Association */
    0x00,   /* bFirstInterface: 0 */
    0x02,   /* bInterfaceCount: 2 */
    0x02,   /* bFunctionClass: CDC */
    0x02,   /* bFunctionSubClass: ACM */
    0x01,   /* bFunctionProtocol: AT commands */
    0x00,   /* iFunction */

    /************ Interface 0: CDC 通信接口 ************/
    0x09,   /* bLength */
    0x04,   /* bDescriptorType: Interface */
    0x00,   /* bInterfaceNumber: 0 */
    0x00,   /* bAlternateSetting */
    0x01,   /* bNumEndpoints: 1 (notification) */
    0x02,   /* bInterfaceClass: CDC */
    0x02,   /* bInterfaceSubClass: ACM */
    0x01,   /* bInterfaceProtocol: AT commands */
    0x00,   /* iInterface */

    /************ CDC 功能描述符（Header / Call Management / ACM / Union） ************/
    0x05, 0x24, 0x00, 0x10, 0x01,   /* Header: bcdCDC 1.10 */
    0x05, 0x24, 0x01, 0x00, 0x01,   /* Call Management: 无呼叫管理，数据在接口 1 */
    0x04, 0x24, 0x02, 0x02,         /* ACM: 支持 Get/Set Line Coding */
    0x05, 0x24, 0x06, 0x00, 0x01,   /* Union: 通信接口 0 + 数据接口 1 */

    /************ EP3 IN: CDC 通知（中断，设备不主动发送） ************/
    0x07,   /* bLength */
    0x05,   /* bDescriptorType: Endpoint */
    0x83,   /* bEndpointAddress: IN 3 */
    0x03,   /* bmAttributes: Interrupt */
    0x08,   /* wMaxPacketSize: 8 */
    0x00,
    0x01,   /* bInterval: 1 ms */

    /************ Interface 1: CDC 数据接口 ************/
    0x09,   /* bLength */
    0x04,   /* bDescriptorType: Interface */
    0x01,   /* bInterfaceNumber: 1 */
    0x00,   /* bAlternateSetting */
    0x02,   /* bNumEndpoints: 2 (bulk IN/OUT) */
    0x0A,   /* bInterfaceClass: CDC Data */
    0x00,   /* bInterfaceSubClass */
    0x00,   /* bInterfaceProtocol */
    0x00,   /* iInterface */

    /************ EP4 OUT: CDC 数据接收（批量） ************/
    0x07,   /* bLength */
    0x05,   /* bDescriptorType: Endpoint */
    0x04,   /* bEndpointAddress: OUT 4 */
    0x02,   /* bmAttributes: Bulk */
    0x40,   /* wMaxPacketSize: 64 */
    0x00,
    0x00,   /* bInterval */

    /************ EP5 IN: CDC 数据发送（批量） ************/
    0x07,   /* bLength */
    0x05,   /* bDescriptorType: Endpoint */
    0x85,   /* bEndpointAddress: IN 5 */
    0x02,   /* bmAttributes: Bulk */
    0x40,   /* wMaxPacketSize: 64 */
    0x00,
    0x00,   /* bInterval */
#endif

#if APP_USB_MSC_EN
    /************ Interface: Mass Storage（有 CDC 时为接口 2，否则为 0） ************/
    /* 09 */
    0x09,   /* bLength: Interface Descriptor size */
    0x04,   /* bDescriptorType: */
    /*      Interface descriptor type */
#if APP_USB_VCP_EN
    0x02,   /* bInterfaceNumber: 2 */
#else
    0x00,   /* bInterfaceNumber: 0 */
#endif
    0x00,   /* bAlternateSetting: Alternate setting */
    0x02,   /* bNumEndpoints*/
    0x08,   /* bInterfaceClass: MASS STORAGE Class */
    0x06,   /* bInterfaceSubClass : SCSI transparent*/
    0x50,   /* nInterfaceProtocol */
    4,          /* iInterface: */
    /* 18 */
    0x07,   /*Endpoint descriptor length = 7*/
    0x05,   /*Endpoint descriptor type */
    0x81,   /*Endpoint address (IN, address 1) */
    0x02,   /*Bulk endpoint type */
    0x40,   /*Maximum packet size (64 bytes) */
    0x00,
    0x00,   /*Polling interval in milliseconds */
    /* 25 */
    0x07,   /*Endpoint descriptor length = 7 */
    0x05,   /*Endpoint descriptor type */
    0x02,   /*Endpoint address (OUT, address 2) */
    0x02,   /*Bulk endpoint type */
    0x40,   /*Maximum packet size (64 bytes) */
    0x00,
    0x00     /*Polling interval in milliseconds*/
    /*32*/
#endif
  };
const uint8_t MASS_StringLangID[MASS_SIZ_STRING_LANGID] =
  {
    MASS_SIZ_STRING_LANGID,
    0x03,
    0x09,
    0x04
  }
  ;      /* LangID = 0x0409: U.S. English */
const uint8_t MASS_StringVendor[MASS_SIZ_STRING_VENDOR] =
  {
    MASS_SIZ_STRING_VENDOR, /* Size of manufacturer string */
    0x03,           /* bDescriptorType = String descriptor */
    /* Manufacturer: "STMicroelectronics" */
    'S', 0, 'T', 0, 'M', 0, 'i', 0, 'c', 0, 'r', 0, 'o', 0, 'e', 0,
    'l', 0, 'e', 0, 'c', 0, 't', 0, 'r', 0, 'o', 0, 'n', 0, 'i', 0,
    'c', 0, 's', 0
  };
const uint8_t MASS_StringProduct[MASS_SIZ_STRING_PRODUCT] =
  {
    MASS_SIZ_STRING_PRODUCT,
    0x03,
    /* Product name: "STM32F10x:USB Mass Storage" */
    'S', 0, 'T', 0, 'M', 0, '3', 0, '2', 0, ' ', 0, 'M', 0, 'a', 0, 's', 0,
    's', 0, ' ', 0, 'S', 0, 't', 0, 'o', 0, 'r', 0, 'a', 0, 'g', 0, 'e', 0

  };

uint8_t MASS_StringSerial[MASS_SIZ_STRING_SERIAL] =
  {
    MASS_SIZ_STRING_SERIAL,
    0x03,
    /* Serial number*/
    'S', 0, 'T', 0, 'M', 0, '3', 0, '2', 0
  };
const uint8_t MASS_StringInterface[MASS_SIZ_STRING_INTERFACE] =
  {
    MASS_SIZ_STRING_INTERFACE,
    0x03,
    /* Interface 0: "ST Mass" */
    'S', 0, 'T', 0, ' ', 0, 'M', 0, 'a', 0, 's', 0, 's', 0
  };

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/
