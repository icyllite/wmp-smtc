#ifndef WMP_SMTC_WMP_PLUGIN_H
#define WMP_SMTC_WMP_PLUGIN_H

#include <unknwn.h>
#include <windows.h>

void DllAddRef(void);
void DllRelease(void);

HRESULT WmpSmtcPlugin_CreateInstance(REFIID riid, void **ppvObject);

#endif /* WMP_SMTC_WMP_PLUGIN_H */
