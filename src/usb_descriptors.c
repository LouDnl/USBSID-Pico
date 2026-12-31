/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * usb_descriptors.c
 * This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
 *
 * The MIT License (MIT)
 *
 * Copyright (c) 2019 Ha Thach (tinyusb.org)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 */

#include <stdio.h>

#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "tusb.h"

#include <globals.h>
#if defined(USE_USB_NET)
#include <net_usb.h>
#endif


/* MCU */
extern uint64_t mcu_get_unique_id(void);

/* USB Constants */
#define USB_PID 0x4011  /* USBSID uses TinyUSB variation ~ 1x CDC + 1x MIDI (Vendor not included) */
#define USB_VID 0xCAFE  /* USBSID uses TinyUSB default - Previous versions used 0x5553 */
#define USB_BCD 0x0210
#define USB_BCD_DEVICE_NCM 0x0102  /* bcdDevice with USB net enabled */

/* Device Descriptors */
tusb_desc_device_t const desc_device =
{
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = USB_BCD, // at least 2.1 or 3.x for BOS

    // Use Interface Association Descriptor (IAD) for CDC
    // As required by USB Specs IAD's subclass must be common class (2) and protocol must be IAD (1)
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,

    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    /* Needs a bump when Vendor itf number changes due to Windows registry caching:
       0x0100 = layout without SID stream itf 7, 0x0101 = with (USE_SID_STREAM),
       USB_BCD_DEVICE_NCM = with CDC-NCM network itf pair (USB net enabled, stream on or off) */
#if defined(USE_SID_STREAM)
    .bcdDevice          = 0x0101,  /* Device release number in binary-coded decimal */
#else
    .bcdDevice          = 0x0100,  /* Device release number in binary-coded decimal */
#endif

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

/**
 * @brief TinyUSB descriptor callback, invoked when GET DEVICE DESCRIPTOR is received
 *
 * @return uint8_t const* pointer to a static device descriptor
 */
uint8_t const * tud_descriptor_device_cb(void)
{
#if defined(USE_USB_NET)
  if (net_usb_is_enabled()) {
    static tusb_desc_device_t desc_device_ncm;
    desc_device_ncm = desc_device;
    desc_device_ncm.bcdDevice = USB_BCD_DEVICE_NCM;
    return (uint8_t const *) &desc_device_ncm;
  }
#endif
  return (uint8_t const *) &desc_device;
}

/* Configuration Descriptor */
enum
{
  ITF_NUM_CDC = 0,         /* CDC -> Data */
  ITF_NUM_CDC_DATA,        /* This gets the descriptor of CDC */
  ITF_NUM_MIDI,            /* Midi */
  ITF_NUM_MIDI_STREAMING,  /* This has to be here, even if not used! */
  ITF_NUM_VENDOR,          /* Vendor -> WebUSB */
  ITF_NUM_CDC_2,           /* CDC -> WebSerial */
  ITF_NUM_CDC_DATA_2,      /* CDC -> WebSerial */
#if defined(USE_SID_STREAM)
  ITF_NUM_VENDOR_2,        /* Vendor -> SID stream */
#endif
#if defined(USB_PRINTF)
  ITF_NUM_CDC_3,      /* USB UART */
  ITF_NUM_CDC_DATA_3, /* USB UART */
#endif
#if defined(USE_USB_NET)
  ITF_NUM_NCM,        /* CDC-NCM -> USB network, always last */
  ITF_NUM_NCM_DATA,   /* CDC-NCM data */
#endif
  ITF_NUM_TOTAL
};

/* Endpoint config constants */
#define EPNUM_CDC_NOTIF   0x81 /* CDC libusb/WinUSB (Linux+MacOs/Windows) */
#define EPNUM_CDC_OUT     0x02 /* CDC libusb/WinUSB (Linux+MacOs/Windows) */
#define EPNUM_CDC_IN      0x82 /* CDC libusb/WinUSB (Linux+MacOs/Windows) */
#define EPNUM_MIDI_OUT    0x03 /* Midi Out (unused) */
#define EPNUM_MIDI_IN     0x83 /* Midi In (+ ASID) */
#define EPNUM_VENDOR_OUT  WUSB_EP_OUT /* Vendor/WebUSB */
#define EPNUM_VENDOR_IN   WUSB_EP_IN  /* Vendor/WebUSB */
#define EPNUM_CDC2_NOTIF  0x85 /* WebSerial */
#define EPNUM_CDC2_OUT    0x06 /* WebSerial */
#define EPNUM_CDC2_IN     0x86 /* WebSerial */
#if defined(USE_SID_STREAM)
#define EPNUM_VENDOR2_OUT STREAM_EP_OUT /* Vendor SID stream */
#define EPNUM_VENDOR2_IN  STREAM_EP_IN  /* Vendor SID stream */
#endif
#if defined(USB_PRINTF)
#define EPNUM_CDC3_NOTIF  0x88 /* USB UART */
#define EPNUM_CDC3_OUT    0x09 /* USB UART */
#define EPNUM_CDC3_IN     0x89 /* USB UART */
#endif
#if defined(USE_USB_NET)
#define EPNUM_NCM_NOTIF   0x8A /* USB network notification */
#define EPNUM_NCM_OUT     0x0B /* USB network */
#define EPNUM_NCM_IN      0x8B /* USB network */
#endif

#define USBD_CDC_CMD_MAX_SIZE         8
#define USBD_CDC_IN_OUT_MAX_SIZE     64
#define USBD_MIDI_IN_OUT_MAX_SIZE    64
#define USBD_VENDOR_IN_OUT_MAX_SIZE  64
#if defined(USE_USB_NET)
#define USBD_NCM_NOTIF_MAX_SIZE      64
#endif

#if defined(USE_SID_STREAM)
#define STREAM_DESC_LEN TUD_VENDOR_DESC_LEN
#else
#define STREAM_DESC_LEN 0
#endif
#if defined(USB_PRINTF)
#define CDC3_DESC_LEN TUD_CDC_DESC_LEN
#else
#define CDC3_DESC_LEN 0
#endif
#if defined(USE_USB_NET)
#define NCM_DESC_LEN TUD_CDC_NCM_DESC_LEN
#else
#define NCM_DESC_LEN 0
#endif
#define CONFIG_TOTAL_LEN ( \
  TUD_CONFIG_DESC_LEN +    \
  TUD_CDC_DESC_LEN +       \
  TUD_MIDI_DESC_LEN +      \
  TUD_VENDOR_DESC_LEN +    \
  TUD_CDC_DESC_LEN +       \
  STREAM_DESC_LEN +        \
  CDC3_DESC_LEN +          \
  NCM_DESC_LEN)

/* String descriptor indexes after the WebSerial CDC (7) */
#if defined(USE_SID_STREAM)
#define STRID_VENDOR_2 8
#define STRID_CDC_3    9
#else
#define STRID_CDC_3    8
#endif
#if defined(USE_USB_NET)
/* NCM strings follow the last existing string index */
#if defined(USB_PRINTF)
#define STRID_NCM      (STRID_CDC_3 + 1)
#elif defined(USE_SID_STREAM)
#define STRID_NCM      (STRID_VENDOR_2 + 1)
#else
#define STRID_NCM      8
#endif
#define STRID_NCM_MAC  (STRID_NCM + 1)
#endif


/* Full speed configuration */
uint8_t const desc_fs_configuration[] =
{
  // Config number, interface count, string index, total length, attribute, power in mA
  TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 500),

  // Interface number, string index, EP notification address and size, EP data address (out, in) and size.
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, USBD_CDC_CMD_MAX_SIZE, EPNUM_CDC_OUT, EPNUM_CDC_IN, USBD_CDC_IN_OUT_MAX_SIZE),

  // Interface number, string index, EP Out & EP In address, EP size
  TUD_MIDI_DESCRIPTOR(ITF_NUM_MIDI, 5, EPNUM_MIDI_OUT, EPNUM_MIDI_IN, USBD_MIDI_IN_OUT_MAX_SIZE),

  // Interface number, string index, EP Out & IN address, EP size
  TUD_VENDOR_DESCRIPTOR(ITF_NUM_VENDOR, 6, EPNUM_VENDOR_OUT, EPNUM_VENDOR_IN, USBD_VENDOR_IN_OUT_MAX_SIZE),

  // Interface number, string index, EP notification address and size, EP data address (out, in) and size.
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC_2, 7, EPNUM_CDC2_NOTIF, USBD_CDC_CMD_MAX_SIZE, EPNUM_CDC2_OUT, EPNUM_CDC2_IN, USBD_CDC_IN_OUT_MAX_SIZE),

#if defined(USE_SID_STREAM)
  // Interface number, string index, EP Out & IN address, EP size
  TUD_VENDOR_DESCRIPTOR(ITF_NUM_VENDOR_2, STRID_VENDOR_2, EPNUM_VENDOR2_OUT, EPNUM_VENDOR2_IN, USBD_VENDOR_IN_OUT_MAX_SIZE),
#endif

#if defined(USB_PRINTF)
  // Interface number, string index, EP notification address and size, EP data address (out, in) and size.
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC_3, STRID_CDC_3, EPNUM_CDC3_NOTIF, USBD_CDC_CMD_MAX_SIZE, EPNUM_CDC3_OUT, EPNUM_CDC3_IN, USBD_CDC_IN_OUT_MAX_SIZE),
#endif

#if defined(USE_USB_NET)
  // Interface number, string index, MAC string index, EP notification address and size, EP data address (out, in), size, max segment size.
  TUD_CDC_NCM_DESCRIPTOR(ITF_NUM_NCM, STRID_NCM, STRID_NCM_MAC, EPNUM_NCM_NOTIF, USBD_NCM_NOTIF_MAX_SIZE, EPNUM_NCM_OUT, EPNUM_NCM_IN, CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
#endif
};

/* Some Microsoft mumbo jumbo 🪄 */
#define MS_OS_20_REG_PROP_LEN     0x84  /* 8 + name 0x2A + 2 + data 0x50 */
#define MS_OS_20_FUNC_SUBSET_LEN  (0x08 + 0x14 + MS_OS_20_REG_PROP_LEN)
#if defined(USE_SID_STREAM)
#define MS_OS_20_FUNC_SUBSETS     2  /* WebUSB + SID stream */
#else
#define MS_OS_20_FUNC_SUBSETS     1  /* WebUSB */
#endif
#if defined(USE_USB_NET)
#define MS_OS_20_NCM_SUBSET_LEN   (0x08 + 0x14)  /* Function header + WINNCM compatible ID */
#else
#define MS_OS_20_NCM_SUBSET_LEN   0
#endif
#define MS_OS_20_DESC_LEN         (0x0A + 0x08 + (MS_OS_20_FUNC_SUBSETS * MS_OS_20_FUNC_SUBSET_LEN) + MS_OS_20_NCM_SUBSET_LEN)
#define BOS_TOTAL_LEN             (TUD_BOS_DESC_LEN + TUD_BOS_WEBUSB_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)

#if defined(USE_USB_NET)
/* Descriptor lengths without the NCM parts, which are last in both sets */
#define CONFIG_BASE_LEN           (CONFIG_TOTAL_LEN - NCM_DESC_LEN)
#define MS_OS_20_BASE_LEN         (MS_OS_20_DESC_LEN - MS_OS_20_NCM_SUBSET_LEN)

/**
 * @brief Write a little endian 16 bit descriptor field
 *
 * @param uint8_t * p field address
 * @param uint16_t v value
 */
static void desc_put_u16(uint8_t *p, uint16_t v)
{
  p[0] = TU_U16_LOW(v);
  p[1] = TU_U16_HIGH(v);
}
#endif /* USE_USB_NET */

/* BOS Descriptor is required for WebUSB */
uint8_t const desc_bos[] =
{
  // total length, number of device caps
  TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 2),

  // Vendor Code, iLandingPage
  TUD_BOS_WEBUSB_DESCRIPTOR(VENDOR_REQUEST_WEBUSB, 1),

  // Microsoft OS 2.0 descriptor
  TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, VENDOR_REQUEST_MICROSOFT)
};

/**
 * @brief TinyUSB BOS descriptor callback, required for WebUSB
 *
 * @return uint8_t const* pointer to a static BOS descriptor
 */
uint8_t const * tud_descriptor_bos_cb(void)
{
#if defined(USE_USB_NET)
  if (!net_usb_is_enabled()) {
    /* Patch wMSOSDescriptorSetTotalLength of the MS OS 2.0 capability */
    static uint8_t desc_bos_base[sizeof(desc_bos)];
    memcpy(desc_bos_base, desc_bos, sizeof(desc_bos));
    desc_put_u16(&desc_bos_base[TUD_BOS_DESC_LEN + TUD_BOS_WEBUSB_DESC_LEN + 24], MS_OS_20_BASE_LEN);
    return desc_bos_base;
  }
#endif
  return desc_bos;
}

/* MS hassle */
static uint8_t const desc_ms_os_20[] =
{
  // Set header: length, type, windows version, total length
  U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR), U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_OS_20_DESC_LEN),

  // Configuration subset header: length, type, configuration index, reserved, configuration total length
  U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_CONFIGURATION), 0, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN-0x0A),

  /* Function subset 1: WebUSB vendor interface */
  // Function Subset header: length, type, first interface, reserved, subset length
  U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), ITF_NUM_VENDOR, 0, U16_TO_U8S_LE(MS_OS_20_FUNC_SUBSET_LEN),

  // MS OS 2.0 Compatible ID descriptor: length, type, compatible ID, sub compatible ID
  U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID), 'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // sub-compatible

  // MS OS 2.0 Registry property descriptor: length, type
  U16_TO_U8S_LE(MS_OS_20_REG_PROP_LEN), U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
  U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A), // wPropertyDataType, wPropertyNameLength and PropertyName "DeviceInterfaceGUIDs\0" in UTF-16
  'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00,
  'r', 0x00, 'f', 0x00, 'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00, 'D', 0x00, 's', 0x00, 0x00, 0x00,
  U16_TO_U8S_LE(0x0050), // wPropertyDataLength
  // bPropertyData: "{975F44D9-0D08-43FD-8B3E-127CA8AFFF9D}"
  '{', 0x00, '9', 0x00, '7', 0x00, '5', 0x00, 'F', 0x00, '4', 0x00, '4', 0x00, 'D', 0x00, '9', 0x00, '-', 0x00,
  '0', 0x00, 'D', 0x00, '0', 0x00, '8', 0x00, '-', 0x00, '4', 0x00, '3', 0x00, 'F', 0x00, 'D', 0x00, '-', 0x00,
  '8', 0x00, 'B', 0x00, '3', 0x00, 'E', 0x00, '-', 0x00, '1', 0x00, '2', 0x00, '7', 0x00, 'C', 0x00, 'A', 0x00,
  '8', 0x00, 'A', 0x00, 'F', 0x00, 'F', 0x00, 'F', 0x00, '9', 0x00, 'D', 0x00, '}', 0x00, 0x00, 0x00, 0x00, 0x00,

#if defined(USE_SID_STREAM)
  /* Function subset 2: SID stream vendor interface */
  // Function Subset header: length, type, first interface, reserved, subset length
  U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), ITF_NUM_VENDOR_2, 0, U16_TO_U8S_LE(MS_OS_20_FUNC_SUBSET_LEN),

  // MS OS 2.0 Compatible ID descriptor: length, type, compatible ID, sub compatible ID
  U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID), 'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // sub-compatible

  // MS OS 2.0 Registry property descriptor: length, type
  U16_TO_U8S_LE(MS_OS_20_REG_PROP_LEN), U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
  U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A), // wPropertyDataType, wPropertyNameLength and PropertyName "DeviceInterfaceGUIDs\0" in UTF-16
  'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00,
  'r', 0x00, 'f', 0x00, 'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00, 'D', 0x00, 's', 0x00, 0x00, 0x00,
  U16_TO_U8S_LE(0x0050), // wPropertyDataLength
  // bPropertyData: "{91D2845B-F376-41DF-972B-3A2E580F17B5}"
  '{', 0x00, '9', 0x00, '1', 0x00, 'D', 0x00, '2', 0x00, '8', 0x00, '4', 0x00, '5', 0x00, 'B', 0x00, '-', 0x00,
  'F', 0x00, '3', 0x00, '7', 0x00, '6', 0x00, '-', 0x00, '4', 0x00, '1', 0x00, 'D', 0x00, 'F', 0x00, '-', 0x00,
  '9', 0x00, '7', 0x00, '2', 0x00, 'B', 0x00, '-', 0x00, '3', 0x00, 'A', 0x00, '2', 0x00, 'E', 0x00, '5', 0x00,
  '8', 0x00, '0', 0x00, 'F', 0x00, '1', 0x00, '7', 0x00, 'B', 0x00, '5', 0x00, '}', 0x00, 0x00, 0x00, 0x00, 0x00
#endif /* USE_SID_STREAM */
#if defined(USE_USB_NET)
#if defined(USE_SID_STREAM)
  ,
#endif
  /* Function subset NCM: USB network interface, Windows inbox WINNCM driver */
  // Function Subset header: length, type, first interface, reserved, subset length
  U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), ITF_NUM_NCM, 0, U16_TO_U8S_LE(MS_OS_20_NCM_SUBSET_LEN),

  // MS OS 2.0 Compatible ID descriptor: length, type, compatible ID, sub compatible ID
  U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID), 'W', 'I', 'N', 'N', 'C', 'M', 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00  // sub-compatible
#endif /* USE_USB_NET */
};

TU_VERIFY_STATIC(sizeof(desc_ms_os_20) == MS_OS_20_DESC_LEN, "Incorrect size");
TU_VERIFY_STATIC(sizeof(desc_fs_configuration) == CONFIG_TOTAL_LEN, "CONFIG_TOTAL_LEN out of sync");
TU_VERIFY_STATIC(ITF_NUM_VENDOR == WUSB_ITF_NUM, "WUSB_ITF_NUM out of sync");
#if defined(USE_SID_STREAM)
TU_VERIFY_STATIC(ITF_NUM_VENDOR_2 == (int)STREAM_ITF_NUM, "STREAM_ITF_NUM out of sync");
#endif
#if defined(USE_USB_NET)
/* NCM pair is appended last, existing interfaces keep their numbers */
#if defined(USE_SID_STREAM) && defined(USB_PRINTF)
#define ITF_NUM_NCM_EXPECTED 10
#elif defined(USB_PRINTF)
#define ITF_NUM_NCM_EXPECTED 9
#elif defined(USE_SID_STREAM)
#define ITF_NUM_NCM_EXPECTED 8
#else
#define ITF_NUM_NCM_EXPECTED 7
#endif
TU_VERIFY_STATIC(ITF_NUM_CDC_2 == 5, "CDC2 itf number moved");
TU_VERIFY_STATIC(ITF_NUM_NCM == ITF_NUM_NCM_EXPECTED, "NCM itf number out of sync");
TU_VERIFY_STATIC(ITF_NUM_NCM_DATA == ITF_NUM_NCM + 1, "NCM data itf must follow NCM itf");
TU_VERIFY_STATIC(ITF_NUM_NCM_DATA + 1 == ITF_NUM_TOTAL, "NCM itf pair must be last");
#if defined(USE_SID_STREAM)
TU_VERIFY_STATIC(MS_OS_20_DESC_LEN == 366, "MS OS 2.0 length out of sync");
#else
TU_VERIFY_STATIC(MS_OS_20_DESC_LEN == 206, "MS OS 2.0 length out of sync");
#endif
#endif /* USE_USB_NET */

/**
 * @brief Return the Microsoft OS 2.0 descriptor set
 *
 * @return uint8_t const* static descriptor set, total length at offset 8
 */
uint8_t const *usb_desc_ms_os_20(void)
{
#if defined(USE_USB_NET)
  if (!net_usb_is_enabled()) {
    /* Drop the NCM subset, patch set and configuration subset lengths */
    static uint8_t desc_ms_os_20_base[MS_OS_20_BASE_LEN];
    memcpy(desc_ms_os_20_base, desc_ms_os_20, MS_OS_20_BASE_LEN);
    desc_put_u16(&desc_ms_os_20_base[0x08], MS_OS_20_BASE_LEN);
    desc_put_u16(&desc_ms_os_20_base[0x0A + 0x06], MS_OS_20_BASE_LEN - 0x0A);
    return desc_ms_os_20_base;
  }
#endif
  return desc_ms_os_20;
}

/**
 * @brief TinyUSB descriptor callback, invoked when GET CONFIGURATION DESCRIPTOR is received
 *
 * @note the returned descriptor contents must exist long enough for the
 *       transfer to complete
 *
 * @param uint8_t index unused, only a single configuration is supported
 * @return uint8_t const* pointer to a static configuration descriptor
 */
uint8_t const * tud_descriptor_configuration_cb(uint8_t index)
{
  (void) index; // for multiple configurations

#if defined(USE_USB_NET)
  if (!net_usb_is_enabled()) {
    /* Drop the NCM interface pair, patch wTotalLength and bNumInterfaces */
    static uint8_t desc_fs_base[CONFIG_BASE_LEN];
    memcpy(desc_fs_base, desc_fs_configuration, CONFIG_BASE_LEN);
    desc_put_u16(&desc_fs_base[2], CONFIG_BASE_LEN);
    desc_fs_base[4] = ITF_NUM_NCM;
    return desc_fs_base;
  }
#endif

  return desc_fs_configuration;
}

#ifndef USBSID_MANUFACTURER
#define USBSID_MANUFACTURER "ERROR MISSING MANUFACTURER!"
#endif
#ifndef USBSID_PRODUCT
#define USBSID_PRODUCT "ERROR MISSING PRODUCT!"
#endif

/* Static string storage to prevent -O3 optimization issues with macro-defined strings */
static const char usb_manufacturer[] = USBSID_MANUFACTURER;
static const char usb_product[] = USBSID_PRODUCT;

/* String Descriptors */
static const char * const string_desc_arr[] =
{
    (const char[]){0x09, 0x04},  // 0: is supported language is English (0x0409)
    usb_manufacturer,            // 1: Manufacturer
    usb_product,                 // 2: Product
    "USES-MCU-ID",               // 3: Serial, uses chip ID
    "USBSID-Pico Data",          // 4: CDC Interface
    "USBSID-Pico Midi",          // 5: Midi Interface
    "USBSID-Pico WebUSB",        // 6: WebUSB Vendor Interface
    "USBSID-Pico WebSerial",     // 7: CDC Interface
#if defined(USE_SID_STREAM)
    "USBSID-Pico SID Registers", // STRID_VENDOR_2: Vendor Interface
#endif
#if defined(USB_PRINTF)
    "USBSID-Pico USB Uart",      // STRID_CDC_3: CDC Interface
#endif
#if defined(USE_USB_NET)
    "USBSID-Pico NSD Net",       // STRID_NCM: CDC-NCM Interface
    "USES-NCM-MAC",              // STRID_NCM_MAC: MAC address, uses tud_network_mac_address
#endif
};

/* automatically update if an additional string is later added to the table */
#define STRING_DESC_ARR_ELEMENT_COUNT (sizeof(string_desc_arr)/sizeof(string_desc_arr[0]))
#if defined(USE_USB_NET)
#define STRID_COUNT (STRID_NCM_MAC + 1)
#elif defined(USB_PRINTF)
#define STRID_COUNT (STRID_CDC_3 + 1)
#elif defined(USE_SID_STREAM)
#define STRID_COUNT (STRID_VENDOR_2 + 1)
#else
#define STRID_COUNT 8
#endif
TU_VERIFY_STATIC(STRING_DESC_ARR_ELEMENT_COUNT == STRID_COUNT, "String descriptor indexes out of sync");

/* temporary buffer returned from tud_descriptor_string_cb()
 * relies on only a single outstanding call to this function
 * until the buffer is no longer used by caller.
 * "contents must exist long enough for transfer to complete"
 * Safe because each string descriptor is a separate transfer,
 * and only one is handled at a time.
 * Use of "length" is ambiguous (byte count?  element count?),
 * so use more explicit "BYTE_COUNT" or "ELEMENT_COUNT" instead.
 * */
#define MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT 32
static uint16_t _desc_str[MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT];

/**
 * @brief TinyUSB descriptor callback, invoked when GET STRING DESCRIPTOR is received
 *
 * Index 0 returns the supported language id. Index 3 is special-cased to
 * build the USB serial number from the 64-bit MCU unique id, encoded as 16
 * hex nibbles. With USE_USB_NET, index `STRID_NCM_MAC` returns
 * `tud_network_mac_address` as 12 hex nibbles. Any other in-range index is
 * looked up in `string_desc_arr` and converted from ASCII to UTF-16 (capped
 * at `MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT - 1` characters). Out-of-range
 * indices return NULL.
 *
 * @note the returned buffer (`_desc_str`) is static and reused. The caller
 *       must be done with one transfer before this is called again
 *
 * @param uint8_t index
 * @param uint16_t langid unused
 * @return uint16_t const* pointer to the static `_desc_str` buffer, or NULL
 */
uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
  (void) langid;

  uint8_t chr_count;

  if ( index == 0)
  {
    memcpy(&_desc_str[1], string_desc_arr[0], 2);
    chr_count = 1;
  } else if ( index == 3 ) { // special-case for USB Serial number
    /* BOARD ID */
    //  1x  uint16_t for length/type
    // 16x  uint16_t to encode 64-bit value as hex (16x nibbles)
    static_assert(MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT >= 17);
    uint64_t unique_id = mcu_get_unique_id();
    for ( uint_fast8_t t = 0; t < 16; t++ ) {
      uint8_t nibble = (unique_id >> (t * 4u)) & 0xF;
      _desc_str[16-t] = nibble < 10 ? '0' + nibble : 'A' + nibble - 10;
    }
    chr_count = 16;
#if defined(USE_USB_NET)
  } else if ( index == STRID_NCM_MAC ) { // special-case for NCM MAC address
    //  1x  uint16_t for length/type
    // 12x  uint16_t to encode 48-bit MAC as hex (12x nibbles)
    static_assert(MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT >= 13);
    net_usb_mac_setup();
    for ( uint_fast8_t t = 0; t < 6; t++ ) {
      uint8_t hi = (tud_network_mac_address[t] >> 4) & 0xF;
      uint8_t lo = tud_network_mac_address[t] & 0xF;
      _desc_str[1+(t*2)] = hi < 10 ? '0' + hi : 'A' + hi - 10;
      _desc_str[2+(t*2)] = lo < 10 ? '0' + lo : 'A' + lo - 10;
    }
    chr_count = 12;
#endif
  } else if ( index >= STRING_DESC_ARR_ELEMENT_COUNT ) { // if not in table, return NULL
    return NULL;
  } else
  {
    // Note: the 0xEE index string is a Microsoft OS 1.0 Descriptors.
    // https://docs.microsoft.com/en-us/windows-hardware/drivers/usbcon/microsoft-defined-usb-descriptors
    const char* str = string_desc_arr[index];

    // Cap at max char
    chr_count = (uint8_t) strlen(str);
    if ( chr_count > MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT-1 ) chr_count = MAXIMUM_DESCRIPTOR_STRING_ELEMENT_COUNT-1;

    // Convert ASCII string into UTF-16
    for(uint8_t i=0; i<chr_count; i++)
    {
      _desc_str[1+i] = str[i];
    }
  }

  // first byte is length (including header), second byte is string type
  _desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8 ) | (2*chr_count + 2));

  return _desc_str;
}
