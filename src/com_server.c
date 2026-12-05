#include <initguid.h>
#include <unknwn.h>
#include <windows.h>

#include "plugin_guids.h"
#include "wmp_plugin.h"

#ifndef PLUGIN_TYPE_BACKGROUND
#define PLUGIN_TYPE_BACKGROUND 0x00000001
#endif
#ifndef PLUGIN_FLAGS_INSTALLAUTORUN
#define PLUGIN_FLAGS_INSTALLAUTORUN 0x40000000
#endif

static HINSTANCE g_hInstance = NULL;
static volatile LONG g_cDllRef = 0;

void DllAddRef(void) { InterlockedIncrement(&g_cDllRef); }

void DllRelease(void) { InterlockedDecrement(&g_cDllRef); }

static void NotifyWmpPluginAddRemove(void) {
  UINT msg = RegisterWindowMessageW(L"WMPlayer_PluginAddRemove");
  if (msg != 0) {
    PostMessageW(HWND_BROADCAST, msg, 0, 0);
  }
}

// IClassFactory thing

typedef struct WmpSmtcClassFactory {
  IClassFactory iface;
} WmpSmtcClassFactory;

static HRESULT STDMETHODCALLTYPE ClassFactory_QueryInterface(
    IClassFactory *This, REFIID riid, void **ppvObject) {
  if (!ppvObject) {
    return E_POINTER;
  }
  *ppvObject = NULL;

  if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) {
    *ppvObject = This;
    IClassFactory_AddRef(This);
    return S_OK;
  }
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE ClassFactory_AddRef(IClassFactory *This) {
  (void)This;
  DllAddRef();
  return 2;
}

static ULONG STDMETHODCALLTYPE ClassFactory_Release(IClassFactory *This) {
  (void)This;
  DllRelease();
  return 1;
}

static HRESULT STDMETHODCALLTYPE ClassFactory_CreateInstance(
    IClassFactory *This, IUnknown *pUnkOuter, REFIID riid, void **ppvObject) {
  (void)This;
  if (!ppvObject) {
    return E_POINTER;
  }
  *ppvObject = NULL;

  if (pUnkOuter != NULL) {
    return CLASS_E_NOAGGREGATION;
  }

  return WmpSmtcPlugin_CreateInstance(riid, ppvObject);
}

static HRESULT STDMETHODCALLTYPE ClassFactory_LockServer(IClassFactory *This,
                                                         BOOL fLock) {
  (void)This;
  if (fLock) {
    DllAddRef();
  } else {
    DllRelease();
  }
  return S_OK;
}

static IClassFactoryVtbl g_ClassFactoryVtbl = {
    ClassFactory_QueryInterface, ClassFactory_AddRef, ClassFactory_Release,
    ClassFactory_CreateInstance, ClassFactory_LockServer};

static WmpSmtcClassFactory g_ClassFactory = {{&g_ClassFactoryVtbl}};

BOOL APIENTRY DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
  (void)lpvReserved;
  if (fdwReason == DLL_PROCESS_ATTACH) {
    g_hInstance = hinstDLL;
    DisableThreadLibraryCalls(hinstDLL);
  }
  return TRUE;
}

STDAPI DllCanUnloadNow(void) { return (g_cDllRef == 0) ? S_OK : S_FALSE; }

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv) {
  if (!ppv) {
    return E_POINTER;
  }
  *ppv = NULL;

  if (!IsEqualCLSID(rclsid, &CLSID_WmpSmtcPlugin)) {
    return CLASS_E_CLASSNOTAVAILABLE;
  }

  return IClassFactory_QueryInterface(&g_ClassFactory.iface, riid, ppv);
}

static HRESULT SetRegString(HKEY hRoot, const wchar_t *subKey,
                            const wchar_t *valueName, const wchar_t *data) {
  HKEY hKey = NULL;
  LSTATUS st = RegCreateKeyExW(hRoot, subKey, 0, NULL, REG_OPTION_NON_VOLATILE,
                               KEY_WRITE, NULL, &hKey, NULL);
  if (st != ERROR_SUCCESS) {
    return HRESULT_FROM_WIN32(st);
  }
  DWORD cbData = (DWORD)((lstrlenW(data) + 1) * sizeof(wchar_t));
  st = RegSetValueExW(hKey, valueName, 0, REG_SZ, (const BYTE *)data, cbData);
  RegCloseKey(hKey);
  return HRESULT_FROM_WIN32(st);
}

static HRESULT SetRegDword(HKEY hRoot, const wchar_t *subKey,
                           const wchar_t *valueName, DWORD data) {
  HKEY hKey = NULL;
  LSTATUS st = RegCreateKeyExW(hRoot, subKey, 0, NULL, REG_OPTION_NON_VOLATILE,
                               KEY_WRITE, NULL, &hKey, NULL);
  if (st != ERROR_SUCCESS) {
    return HRESULT_FROM_WIN32(st);
  }
  st = RegSetValueExW(hKey, valueName, 0, REG_DWORD, (const BYTE *)&data,
                      sizeof(data));
  RegCloseKey(hKey);
  return HRESULT_FROM_WIN32(st);
}

STDAPI DllRegisterServer(void) {
  wchar_t modulePath[MAX_PATH];
  DWORD len = GetModuleFileNameW(g_hInstance, modulePath, MAX_PATH);
  if (len == 0 || len >= MAX_PATH) {
    return HRESULT_FROM_WIN32(GetLastError());
  }

  const wchar_t *clsidKey = L"CLSID\\" WMP_SMTC_CLSID_STR;
  const wchar_t *inprocKey = L"CLSID\\" WMP_SMTC_CLSID_STR L"\\InprocServer32";
  const wchar_t *wmpKey =
      L"Software\\Microsoft\\MediaPlayer\\UIPlugins\\" WMP_SMTC_CLSID_STR;

  HRESULT hr =
      SetRegString(HKEY_CLASSES_ROOT, clsidKey, NULL, WMP_SMTC_FRIENDLY_NAME);
  if (FAILED(hr))
    return hr;

  hr = SetRegString(HKEY_CLASSES_ROOT, inprocKey, NULL, modulePath);
  if (FAILED(hr))
    return hr;

  hr = SetRegString(HKEY_CLASSES_ROOT, inprocKey, L"ThreadingModel",
                    L"Apartment");
  if (FAILED(hr))
    return hr;

  hr = SetRegString(HKEY_LOCAL_MACHINE, wmpKey, L"FriendlyName",
                    WMP_SMTC_FRIENDLY_NAME);
  if (FAILED(hr))
    return hr;

  hr = SetRegString(HKEY_LOCAL_MACHINE, wmpKey, L"Description",
                    WMP_SMTC_DESCRIPTION);
  if (FAILED(hr))
    return hr;

  hr = SetRegDword(HKEY_LOCAL_MACHINE, wmpKey, L"Capabilities",
                   PLUGIN_TYPE_BACKGROUND | PLUGIN_FLAGS_INSTALLAUTORUN);
  if (FAILED(hr))
    return hr;

  SetRegDword(HKEY_CURRENT_USER, wmpKey, L"Running", 1);
  RegDeleteKeyValueW(HKEY_CURRENT_USER, wmpKey, L"AttemptedAutoRun");

  NotifyWmpPluginAddRemove();
  return S_OK;
}

STDAPI DllUnregisterServer(void) {
  const wchar_t *clsidKey = L"CLSID\\" WMP_SMTC_CLSID_STR;
  const wchar_t *wmpKey =
      L"Software\\Microsoft\\MediaPlayer\\UIPlugins\\" WMP_SMTC_CLSID_STR;

  LSTATUS st1 = RegDeleteTreeW(HKEY_LOCAL_MACHINE, wmpKey);
  LSTATUS st2 = RegDeleteTreeW(HKEY_CLASSES_ROOT, clsidKey);

  NotifyWmpPluginAddRemove();

  if (st1 != ERROR_SUCCESS && st1 != ERROR_FILE_NOT_FOUND) {
    return HRESULT_FROM_WIN32(st1);
  }
  if (st2 != ERROR_SUCCESS && st2 != ERROR_FILE_NOT_FOUND) {
    return HRESULT_FROM_WIN32(st2);
  }
  return S_OK;
}
