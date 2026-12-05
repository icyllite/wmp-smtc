#ifndef WMP_SMTC_PLUGIN_GUIDS_H
#define WMP_SMTC_PLUGIN_GUIDS_H

#include <guiddef.h>

// {A7C4E912-3B6F-4D8A-9C21-5E8F0B4A7D31}
DEFINE_GUID(CLSID_WmpSmtcPlugin, 0xa7c4e912, 0x3b6f, 0x4d8a, 0x9c, 0x21, 0x5e,
            0x8f, 0x0b, 0x4a, 0x7d, 0x31);

#define WMP_SMTC_CLSID_STR L"{A7C4E912-3B6F-4D8A-9C21-5E8F0B4A7D31}"
#define WMP_SMTC_FRIENDLY_NAME L"SMTC for WMP"
#define WMP_SMTC_DESCRIPTION                                                   \
  L"Exposes Windows Media Player 12 music info and transport controls to "     \
  L"Windows 10/11 SMTC"

#endif /* WMP_SMTC_PLUGIN_GUIDS_H */
