#include <windows.h>
#include <commctrl.h>
#include <math.h>
#include <oaidl.h>
#include <ocidl.h>
#include <shlwapi.h>
#include <wchar.h>
#include <wmp.h>
#include <wmpids.h>

#include "smtc_bridge.h"
#include "wmp_plugin.h"

// IWMPPluginUI declaration (extracted from wmpplug.h to avoid obnoxious c++
// stuff i hate c++)

#ifndef __IWMPPluginUI_FWD_DEFINED__
#define __IWMPPluginUI_FWD_DEFINED__
typedef interface IWMPPluginUI IWMPPluginUI;
#endif

// {4C5E8F9F-AD3E-4bf9-9753-FCD30D6D38DD}
static const IID IID_IWMPPluginUI_Local = {
    0x4c5e8f9f,
    0xad3e,
    0x4bf9,
    {0x97, 0x53, 0xfc, 0xd3, 0x0d, 0x6d, 0x38, 0xdd}};

typedef struct IWMPPluginUIVtbl {
  BEGIN_INTERFACE
  HRESULT(STDMETHODCALLTYPE *QueryInterface)(IWMPPluginUI *This, REFIID riid,
                                             void **ppvObject);
  ULONG(STDMETHODCALLTYPE *AddRef)(IWMPPluginUI *This);
  ULONG(STDMETHODCALLTYPE *Release)(IWMPPluginUI *This);
  HRESULT(STDMETHODCALLTYPE *SetCore)(IWMPPluginUI *This, IWMPCore *pCore);
  HRESULT(STDMETHODCALLTYPE *Create)(IWMPPluginUI *This, HWND hwndParent,
                                     HWND *phwndWindow);
  HRESULT(STDMETHODCALLTYPE *Destroy)(IWMPPluginUI *This);
  HRESULT(STDMETHODCALLTYPE *DisplayPropertyPage)(IWMPPluginUI *This,
                                                  HWND hwndParent);
  HRESULT(STDMETHODCALLTYPE *GetProperty)(IWMPPluginUI *This,
                                          const WCHAR *pwszName,
                                          VARIANT *pvarProperty);
  HRESULT(STDMETHODCALLTYPE *SetProperty)(IWMPPluginUI *This,
                                          const WCHAR *pwszName,
                                          const VARIANT *pvarProperty);
  HRESULT(STDMETHODCALLTYPE *TranslateAccelerator)(IWMPPluginUI *This,
                                                   LPMSG lpmsg);
  END_INTERFACE
} IWMPPluginUIVtbl;

interface IWMPPluginUI { CONST_VTBL struct IWMPPluginUIVtbl *lpVtbl; };

#define IWMPPluginUI_QueryInterface(This, riid, ppvObject)                     \
  ((This)->lpVtbl->QueryInterface(This, riid, ppvObject))
#define IWMPPluginUI_AddRef(This) ((This)->lpVtbl->AddRef(This))
#define IWMPPluginUI_Release(This) ((This)->lpVtbl->Release(This))

// helpers

#define WM_APP_SMTC_CMD (WM_APP + 101)
#define TIMER_TIMELINE_ID 1
#define TIMER_TIMELINE_MS 500

static const wchar_t *HELPER_WND_CLASS = L"WmpSmtcPluginHelperWindow";

typedef struct WmpSmtcPlugin {
  IWMPPluginUI pluginIface;
  IDispatch eventsIface;
  volatile LONG refCount;

  IWMPCore *pCore;
  IConnectionPoint *pConnectionPoint;
  DWORD dwAdviseCookie;

  HWND hwndHelper;
  HWND hwndSmtcOwner;
  HWND hwndSubclassed;
  SmtcBridge *smtc;
  WMPPlayState lastPlayState;
  wchar_t lastSourceUrl[MAX_PATH];
  wchar_t lastTitle[512];
  double lastPosSec;
  double lastDurationSec;
  ULONGLONG lastPosTickMs;
} WmpSmtcPlugin;

static WmpSmtcPlugin *PluginFromEvents(IDispatch *This) {
  return (WmpSmtcPlugin *)((BYTE *)This - offsetof(WmpSmtcPlugin, eventsIface));
}

typedef struct FindWmpWndCtx {
  DWORD pid;
  HWND hwnd;
} FindWmpWndCtx;

static BOOL CALLBACK EnumWmpWindowProc(HWND hwnd, LPARAM lParam) {
  FindWmpWndCtx *ctx = (FindWmpWndCtx *)lParam;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != ctx->pid) {
    return TRUE;
  }
  wchar_t cls[64] = {0};
  if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0 &&
      (wcscmp(cls, L"WMPlayerApp") == 0 ||
       wcscmp(cls, L"WMP Skin Host") == 0)) {
    ctx->hwnd = hwnd;
    return FALSE;
  }
  return TRUE;
}

static HWND FindCurrentProcessWmpWindow(void) {
  FindWmpWndCtx ctx = {GetCurrentProcessId(), NULL};
  EnumWindows(EnumWmpWindowProc, (LPARAM)&ctx);
  return ctx.hwnd;
}

// metadata and albumart extrator

static void CopyBstrToBuf(BSTR bstr, wchar_t *buf, size_t cchBuf) {
  if (!buf || cchBuf == 0)
    return;
  buf[0] = L'\0';
  if (bstr && bstr[0] != L'\0') {
    wcsncpy_s(buf, cchBuf, bstr, _TRUNCATE);
  }
}

static BOOL TryGetMediaAttr(IWMPMedia *pMedia, const wchar_t *attrName,
                            wchar_t *buf, size_t cchBuf) {
  if (!pMedia || !attrName || !buf || cchBuf == 0)
    return FALSE;
  buf[0] = L'\0';

  BSTR bstrAttr = SysAllocString(attrName);
  if (!bstrAttr)
    return FALSE;

  BSTR bstrVal = NULL;
  HRESULT hr = IWMPMedia_getItemInfo(pMedia, bstrAttr, &bstrVal);
  SysFreeString(bstrAttr);

  if (SUCCEEDED(hr) && bstrVal && bstrVal[0] != L'\0') {
    CopyBstrToBuf(bstrVal, buf, cchBuf);
    SysFreeString(bstrVal);
    return TRUE;
  }
  if (bstrVal)
    SysFreeString(bstrVal);
  return FALSE;
}

static void ResolveAlbumArtPath(const wchar_t *sourceUrl,
                                const wchar_t *collectionId, wchar_t *outPath,
                                size_t cchOut) {
  if (!outPath || cchOut == 0)
    return;
  outPath[0] = L'\0';
  if (!sourceUrl || sourceUrl[0] == L'\0')
    return;

  wchar_t localPath[MAX_PATH] = {0};
  DWORD cchLocal = ARRAYSIZE(localPath);
  if (UrlIsW(sourceUrl, URLIS_FILEURL)) {
    if (FAILED(PathCreateFromUrlW(sourceUrl, localPath, &cchLocal, 0))) {
      return;
    }
  } else {
    wcsncpy_s(localPath, ARRAYSIZE(localPath), sourceUrl, _TRUNCATE);
  }

  if (!PathRemoveFileSpecW(localPath) || localPath[0] == L'\0') {
    return;
  }

  if (collectionId && collectionId[0] != L'\0') {
    wchar_t candidate[MAX_PATH];
    const wchar_t *sizes[] = {L"Large", L"Small"};
    for (size_t i = 0; i < ARRAYSIZE(sizes); i++) {
      _snwprintf_s(candidate, ARRAYSIZE(candidate), _TRUNCATE,
                   L"%s\\AlbumArt_%s_%s.jpg", localPath, collectionId,
                   sizes[i]);
      if (GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES) {
        wcsncpy_s(outPath, cchOut, candidate, _TRUNCATE);
        return;
      }
    }
  }

  static const wchar_t *const kCoverNames[] = {L"Cover.jpg", L"Cover.png",
                                               L"Folder.jpg", L"Folder.png",
                                               L"AlbumArtSmall.jpg"};

  for (size_t i = 0; i < ARRAYSIZE(kCoverNames); i++) {
    wchar_t candidate[MAX_PATH];
    if (PathCombineW(candidate, localPath, kCoverNames[i]) != NULL &&
        GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES) {
      wcsncpy_s(outPath, cchOut, candidate, _TRUNCATE);
      return;
    }
  }
}

static SmtcPlaybackState MapPlayState(WMPPlayState ps) {
  switch (ps) {
  case wmppsPlaying:
    return SMTC_STATE_PLAYING;
  case wmppsPaused:
    return SMTC_STATE_PAUSED;
  case wmppsStopped:
  case wmppsMediaEnded:
    return SMTC_STATE_STOPPED;
  case wmppsTransitioning:
  case wmppsReady:
  case wmppsBuffering:
  case wmppsWaiting:
  case wmppsScanForward:
  case wmppsScanReverse:
    return SMTC_STATE_CHANGING;
  case wmppsUndefined:
  default:
    return SMTC_STATE_CLOSED;
  }
}

static void SyncFromWmp(WmpSmtcPlugin *self) {
  if (!self || !self->pCore || !self->smtc)
    return;

  WMPPlayState playState = wmppsUndefined;
  if (FAILED(IWMPCore_get_playState(self->pCore, &playState))) {
    return;
  }
  self->lastPlayState = playState;

  SmtcMetadata meta;
  ZeroMemory(&meta, sizeof(meta));
  meta.state = MapPlayState(playState);
  meta.kind = SMTC_MEDIA_MUSIC;

  wchar_t title[512] = {0};
  wchar_t artist[512] = {0};
  wchar_t album[512] = {0};
  wchar_t albumArtist[512] = {0};
  wchar_t genre[512] = {0};
  wchar_t trackBuf[64] = {0};
  wchar_t mediaType[64] = {0};
  wchar_t collectionId[128] = {0};
  wchar_t sourceUrl[MAX_PATH] = {0};
  wchar_t thumbPath[MAX_PATH] = {0};

  IWMPControls *pControls = NULL;
  if (SUCCEEDED(IWMPCore_get_controls(self->pCore, &pControls)) && pControls) {
    double pos = 0.0;
    if (SUCCEEDED(IWMPControls_get_currentPosition(pControls, &pos))) {
      meta.position_sec = pos;
    }
    IWMPControls_Release(pControls);
  }

  IWMPMedia *pMedia = NULL;
  if (SUCCEEDED(IWMPCore_get_currentMedia(self->pCore, &pMedia)) && pMedia) {
    double dur = 0.0;
    if (SUCCEEDED(IWMPMedia_get_duration(pMedia, &dur))) {
      meta.duration_sec = dur;
    }

    if (!TryGetMediaAttr(pMedia, L"Title", title, ARRAYSIZE(title))) {
      BSTR bstrName = NULL;
      if (SUCCEEDED(IWMPMedia_get_name(pMedia, &bstrName)) && bstrName) {
        CopyBstrToBuf(bstrName, title, ARRAYSIZE(title));
        SysFreeString(bstrName);
      }
    }

    TryGetMediaAttr(pMedia, L"WM/AlbumTitle", album, ARRAYSIZE(album));
    TryGetMediaAttr(pMedia, L"WM/AlbumArtist", albumArtist,
                    ARRAYSIZE(albumArtist));
    TryGetMediaAttr(pMedia, L"WM/Genre", genre, ARRAYSIZE(genre));

    static const wchar_t *const kArtistAttrs[] = {
        L"WM/AlbumArtist", L"Author",      L"WM/Composer",
        L"WM/Artist",      L"WM/Provider", L"Interpret"};
    for (size_t i = 0; i < ARRAYSIZE(kArtistAttrs); i++) {
      if (TryGetMediaAttr(pMedia, kArtistAttrs[i], artist, ARRAYSIZE(artist))) {
        break;
      }
    }

    if (TryGetMediaAttr(pMedia, L"WM/TrackNumber", trackBuf,
                        ARRAYSIZE(trackBuf))) {
      long trk = _wtol(trackBuf);
      if (trk > 0)
        meta.track_number = (UINT32)trk;
    }

    if (TryGetMediaAttr(pMedia, L"MediaType", mediaType,
                        ARRAYSIZE(mediaType))) {
      if (_wcsicmp(mediaType, L"video") == 0) {
        meta.kind = SMTC_MEDIA_VIDEO;
      } else if (_wcsicmp(mediaType, L"photo") == 0 ||
                 _wcsicmp(mediaType, L"image") == 0) {
        meta.kind = SMTC_MEDIA_IMAGE;
      } else {
        meta.kind = SMTC_MEDIA_MUSIC;
      }
    }

    TryGetMediaAttr(pMedia, L"WMCollectionID", collectionId,
                    ARRAYSIZE(collectionId));

    BSTR bstrUrl = NULL;
    if (SUCCEEDED(IWMPMedia_get_sourceURL(pMedia, &bstrUrl)) && bstrUrl) {
      CopyBstrToBuf(bstrUrl, sourceUrl, ARRAYSIZE(sourceUrl));
      SysFreeString(bstrUrl);
    }

    ResolveAlbumArtPath(sourceUrl, collectionId, thumbPath,
                        ARRAYSIZE(thumbPath));

    IWMPMedia_Release(pMedia);
  }

  meta.title = title;
  meta.artist = artist;
  meta.album = album;
  meta.album_artist = albumArtist;
  meta.genre = genre;
  meta.thumbnail_path = thumbPath[0] ? thumbPath : NULL;

  wcsncpy_s(self->lastSourceUrl, ARRAYSIZE(self->lastSourceUrl), sourceUrl,
            _TRUNCATE);
  wcsncpy_s(self->lastTitle, ARRAYSIZE(self->lastTitle), title, _TRUNCATE);
  self->lastPosSec = meta.position_sec;
  self->lastDurationSec = meta.duration_sec;
  self->lastPosTickMs = GetTickCount64();

  SmtcBridge_Update(self->smtc, &meta);
}

#define WMP_SMTC_SUBCLASS_ID 0x534D5443u

static LRESULT CALLBACK WmpAppSubclassProc(HWND hwnd, UINT uMsg, WPARAM wParam,
                                           LPARAM lParam, UINT_PTR uIdSubclass,
                                           DWORD_PTR dwRefData) {
  (void)uIdSubclass;
  WmpSmtcPlugin *self = (WmpSmtcPlugin *)dwRefData;
  if (uMsg == WM_APPCOMMAND && self && self->smtc) {
    switch (GET_APPCOMMAND_LPARAM(lParam)) {
    case APPCOMMAND_MEDIA_PLAY:
    case APPCOMMAND_MEDIA_PAUSE:
    case APPCOMMAND_MEDIA_PLAY_PAUSE:
    case APPCOMMAND_MEDIA_STOP:
    case APPCOMMAND_MEDIA_PREVIOUSTRACK:
    case APPCOMMAND_MEDIA_NEXTTRACK:
      return TRUE;
    default:
      break;
    }
  }
  return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

static void EnsureSmtcBound(WmpSmtcPlugin *self) {
  if (!self || !self->hwndHelper)
    return;

  HWND wmpWnd = FindCurrentProcessWmpWindow();
  if (wmpWnd && wmpWnd != self->hwndSmtcOwner) {
    if (self->hwndSubclassed) {
      RemoveWindowSubclass(self->hwndSubclassed, WmpAppSubclassProc,
                           WMP_SMTC_SUBCLASS_ID);
      self->hwndSubclassed = NULL;
    }
    if (self->smtc) {
      SmtcBridge_Destroy(self->smtc);
      self->smtc = NULL;
    }
    self->smtc = SmtcBridge_Create(self->hwndHelper, WM_APP_SMTC_CMD, wmpWnd);
    self->hwndSmtcOwner = wmpWnd;
    if (SetWindowSubclass(wmpWnd, WmpAppSubclassProc, WMP_SMTC_SUBCLASS_ID,
                          (DWORD_PTR)self)) {
      self->hwndSubclassed = wmpWnd;
    }
    OutputDebugStringW(L"[wmp_smtc] Bound SMTC to WMPlayerApp window\n");
    SyncFromWmp(self);
  } else if (!self->smtc) {
    HWND owner = wmpWnd ? wmpWnd : self->hwndHelper;
    self->smtc = SmtcBridge_Create(self->hwndHelper, WM_APP_SMTC_CMD, owner);
    self->hwndSmtcOwner = owner;
    if (self->smtc) {
      OutputDebugStringW(L"[wmp_smtc] Bound SMTC to fallback helper window\n");
    }
  }
}

static void SyncTimelineFromWmp(WmpSmtcPlugin *self, BOOL forceUpdate) {
  if (!self || !self->pCore)
    return;

  EnsureSmtcBound(self);
  if (!self->smtc)
    return;

  WMPPlayState ps = wmppsUndefined;
  if (SUCCEEDED(IWMPCore_get_playState(self->pCore, &ps)) &&
      ps != self->lastPlayState) {
    SyncFromWmp(self);
    return;
  }

  if (self->lastPlayState != wmppsPlaying &&
      self->lastPlayState != wmppsPaused) {
    return;
  }

  double pos = 0.0;
  double dur = 0.0;

  IWMPControls *pControls = NULL;
  if (SUCCEEDED(IWMPCore_get_controls(self->pCore, &pControls)) && pControls) {
    IWMPControls_get_currentPosition(pControls, &pos);
    IWMPControls_Release(pControls);
  }

  IWMPMedia *pMedia = NULL;
  if (SUCCEEDED(IWMPCore_get_currentMedia(self->pCore, &pMedia)) && pMedia) {
    wchar_t curUrl[MAX_PATH] = {0};
    wchar_t curTitle[512] = {0};

    BSTR bstrUrl = NULL;
    if (SUCCEEDED(IWMPMedia_get_sourceURL(pMedia, &bstrUrl)) && bstrUrl) {
      CopyBstrToBuf(bstrUrl, curUrl, ARRAYSIZE(curUrl));
      SysFreeString(bstrUrl);
    }
    if (!TryGetMediaAttr(pMedia, L"Title", curTitle, ARRAYSIZE(curTitle))) {
      BSTR bstrName = NULL;
      if (SUCCEEDED(IWMPMedia_get_name(pMedia, &bstrName)) && bstrName) {
        CopyBstrToBuf(bstrName, curTitle, ARRAYSIZE(curTitle));
        SysFreeString(bstrName);
      }
    }

    if (_wcsicmp(curUrl, self->lastSourceUrl) != 0 ||
        wcscmp(curTitle, self->lastTitle) != 0) {
      IWMPMedia_Release(pMedia);
      SyncFromWmp(self);
      return;
    }

    IWMPMedia_get_duration(pMedia, &dur);
    IWMPMedia_Release(pMedia);
  }

  if (!forceUpdate && self->lastPlayState == wmppsPlaying) {
    ULONGLONG nowMs = GetTickCount64();
    double elapsedSec = (double)(nowMs - self->lastPosTickMs) / 1000.0;
    double expectedPos = self->lastPosSec + elapsedSec;
    if (fabs(pos - expectedPos) < 1.5 && fabs(dur - self->lastDurationSec) < 0.5) {
      return;
    }
  }

  self->lastPosSec = pos;
  self->lastDurationSec = dur;
  self->lastPosTickMs = GetTickCount64();
  SmtcBridge_UpdateTimeline(self->smtc, pos, dur);
}

// STA helper

static void HandleSmtcCommand(WmpSmtcPlugin *self, SmtcCommand cmd) {
  if (!self || !self->pCore)
    return;

  IWMPControls *pControls = NULL;
  if (FAILED(IWMPCore_get_controls(self->pCore, &pControls)) || !pControls) {
    return;
  }

  switch (cmd) {
  case SMTC_CMD_PLAY:
    IWMPControls_play(pControls);
    break;
  case SMTC_CMD_PAUSE:
    IWMPControls_pause(pControls);
    break;
  case SMTC_CMD_STOP:
    IWMPControls_stop(pControls);
    break;
  case SMTC_CMD_NEXT:
    IWMPControls_next(pControls);
    break;
  case SMTC_CMD_PREVIOUS:
    IWMPControls_previous(pControls);
    break;
  case SMTC_CMD_SEEK: {
    double seekSec = SmtcBridge_ConsumePendingSeekSec(self->smtc);
    if (seekSec >= 0.0) {
      IWMPControls_put_currentPosition(pControls, seekSec);
      SyncTimelineFromWmp(self, TRUE);
    }
    break;
  }
  default:
    break;
  }

  IWMPControls_Release(pControls);
}

static LRESULT CALLBACK HelperWndProc(HWND hwnd, UINT msg, WPARAM wParam,
                                      LPARAM lParam) {
  WmpSmtcPlugin *self = (WmpSmtcPlugin *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE: {
    CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    return TRUE;
  }
  case WM_APP_SMTC_CMD:
    if (self) {
      HandleSmtcCommand(self, (SmtcCommand)wParam);
    }
    return 0;
  case WM_TIMER:
    if (self && wParam == TIMER_TIMELINE_ID) {
      SyncTimelineFromWmp(self, FALSE);
    }
    return 0;
  default:
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

static HWND CreateHelperWindow(WmpSmtcPlugin *self) {
  HINSTANCE hInst = GetModuleHandleW(NULL);
  WNDCLASSEXW wc;
  ZeroMemory(&wc, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = HelperWndProc;
  wc.hInstance = hInst;
  wc.lpszClassName = HELPER_WND_CLASS;

  RegisterClassExW(&wc);

  return CreateWindowExW(0, HELPER_WND_CLASS, L"WMP SMTC Helper", WS_OVERLAPPED,
                         0, 0, 0, 0, NULL, NULL, hInst, self);
}

// _WMPOCXEvents event sink

static HRESULT STDMETHODCALLTYPE Events_QueryInterface(IDispatch *This,
                                                       REFIID riid,
                                                       void **ppvObject) {
  if (!ppvObject)
    return E_POINTER;
  *ppvObject = NULL;

  if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDispatch) ||
      IsEqualIID(riid, &DIID__WMPOCXEvents)) {
    *ppvObject = This;
    IDispatch_AddRef(This);
    return S_OK;
  }
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Events_AddRef(IDispatch *This) {
  WmpSmtcPlugin *self = PluginFromEvents(This);
  return IWMPPluginUI_AddRef(&self->pluginIface);
}

static ULONG STDMETHODCALLTYPE Events_Release(IDispatch *This) {
  WmpSmtcPlugin *self = PluginFromEvents(This);
  return IWMPPluginUI_Release(&self->pluginIface);
}

static HRESULT STDMETHODCALLTYPE Events_GetTypeInfoCount(IDispatch *This,
                                                         UINT *pctinfo) {
  (void)This;
  if (!pctinfo)
    return E_POINTER;
  *pctinfo = 0;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE Events_GetTypeInfo(IDispatch *This,
                                                    UINT iTInfo, LCID lcid,
                                                    ITypeInfo **ppTInfo) {
  (void)This;
  (void)iTInfo;
  (void)lcid;
  if (!ppTInfo)
    return E_POINTER;
  *ppTInfo = NULL;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Events_GetIDsOfNames(IDispatch *This,
                                                      REFIID riid,
                                                      LPOLESTR *rgszNames,
                                                      UINT cNames, LCID lcid,
                                                      DISPID *rgDispId) {
  (void)This;
  (void)riid;
  (void)rgszNames;
  (void)cNames;
  (void)lcid;
  (void)rgDispId;
  return DISP_E_UNKNOWNNAME;
}

static HRESULT STDMETHODCALLTYPE
Events_Invoke(IDispatch *This, DISPID dispIdMember, REFIID riid, LCID lcid,
              WORD wFlags, DISPPARAMS *pDispParams, VARIANT *pVarResult,
              EXCEPINFO *pExcepInfo, UINT *puArgErr) {
  (void)riid;
  (void)lcid;
  (void)wFlags;
  (void)pDispParams;
  (void)pVarResult;
  (void)pExcepInfo;
  (void)puArgErr;

  WmpSmtcPlugin *self = PluginFromEvents(This);

  switch (dispIdMember) {
  case DISPID_WMPCOREEVENT_OPENSTATECHANGE:
  case DISPID_WMPCOREEVENT_PLAYSTATECHANGE:
  case DISPID_WMPCOREEVENT_NEWSTREAM:
  case DISPID_WMPCOREEVENT_MEDIACHANGE:
  case DISPID_WMPCOREEVENT_CURRENTMEDIAITEMAVAILABLE:
  case DISPID_WMPCOREEVENT_CURRENTPLAYLISTITEMAVAILABLE:
  case DISPID_WMPCOREEVENT_CURRENTITEMCHANGE:
    SyncFromWmp(self);
    break;
  case DISPID_WMPCOREEVENT_POSITIONCHANGE:
    SyncTimelineFromWmp(self, TRUE);
    break;
  default:
    break;
  }

  return S_OK;
}

static IDispatchVtbl g_EventsVtbl = {
    Events_QueryInterface, Events_AddRef,
    Events_Release,        Events_GetTypeInfoCount,
    Events_GetTypeInfo,    Events_GetIDsOfNames,
    Events_Invoke};

// WMP plugin ui

static void TeardownPluginCore(WmpSmtcPlugin *self) {
  if (self->hwndHelper) {
    KillTimer(self->hwndHelper, TIMER_TIMELINE_ID);
  }

  if (self->pConnectionPoint) {
    if (self->dwAdviseCookie != 0) {
      IConnectionPoint_Unadvise(self->pConnectionPoint, self->dwAdviseCookie);
      self->dwAdviseCookie = 0;
    }
    IConnectionPoint_Release(self->pConnectionPoint);
    self->pConnectionPoint = NULL;
  }

  if (self->hwndSubclassed) {
    RemoveWindowSubclass(self->hwndSubclassed, WmpAppSubclassProc,
                         WMP_SMTC_SUBCLASS_ID);
    self->hwndSubclassed = NULL;
  }

  if (self->smtc) {
    SmtcBridge_Destroy(self->smtc);
    self->smtc = NULL;
  }

  if (self->hwndHelper) {
    DestroyWindow(self->hwndHelper);
    self->hwndHelper = NULL;
  }
  self->hwndSmtcOwner = NULL;

  if (self->pCore) {
    IWMPCore_Release(self->pCore);
    self->pCore = NULL;
  }
}

static HRESULT STDMETHODCALLTYPE Plugin_QueryInterface(IWMPPluginUI *This,
                                                       REFIID riid,
                                                       void **ppvObject) {
  if (!ppvObject)
    return E_POINTER;
  *ppvObject = NULL;

  if (IsEqualIID(riid, &IID_IUnknown) ||
      IsEqualIID(riid, &IID_IWMPPluginUI_Local)) {
    *ppvObject = This;
    IWMPPluginUI_AddRef(This);
    return S_OK;
  }
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Plugin_AddRef(IWMPPluginUI *This) {
  WmpSmtcPlugin *self = (WmpSmtcPlugin *)This;
  return (ULONG)InterlockedIncrement(&self->refCount);
}

static ULONG STDMETHODCALLTYPE Plugin_Release(IWMPPluginUI *This) {
  WmpSmtcPlugin *self = (WmpSmtcPlugin *)This;
  ULONG count = (ULONG)InterlockedDecrement(&self->refCount);
  if (count == 0) {
    TeardownPluginCore(self);
    HeapFree(GetProcessHeap(), 0, self);
    DllRelease();
  }
  return count;
}

static HRESULT STDMETHODCALLTYPE Plugin_SetCore(IWMPPluginUI *This,
                                                IWMPCore *pCore) {
  WmpSmtcPlugin *self = (WmpSmtcPlugin *)This;

  TeardownPluginCore(self);

  if (pCore == NULL) {
    return S_OK;
  }

  self->pCore = pCore;
  IWMPCore_AddRef(self->pCore);

  self->hwndHelper = CreateHelperWindow(self);
  if (self->hwndHelper) {
    EnsureSmtcBound(self);
    SetTimer(self->hwndHelper, TIMER_TIMELINE_ID, TIMER_TIMELINE_MS, NULL);
  }

  IConnectionPointContainer *pCPC = NULL;
  if (SUCCEEDED(IWMPCore_QueryInterface(
          self->pCore, &IID_IConnectionPointContainer, (void **)&pCPC)) &&
      pCPC) {
    if (SUCCEEDED(IConnectionPointContainer_FindConnectionPoint(
            pCPC, &DIID__WMPOCXEvents, &self->pConnectionPoint)) &&
        self->pConnectionPoint) {
      IConnectionPoint_Advise(self->pConnectionPoint,
                              (IUnknown *)&self->eventsIface,
                              &self->dwAdviseCookie);
    }
    IConnectionPointContainer_Release(pCPC);
  }

  SyncFromWmp(self);
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE Plugin_Create(IWMPPluginUI *This,
                                               HWND hwndParent,
                                               HWND *phwndWindow) {
  (void)This;
  (void)hwndParent;
  if (phwndWindow)
    *phwndWindow = NULL;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE Plugin_Destroy(IWMPPluginUI *This) {
  (void)This;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE Plugin_DisplayPropertyPage(IWMPPluginUI *This,
                                                            HWND hwndParent) {
  (void)This;
  (void)hwndParent;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Plugin_GetProperty(IWMPPluginUI *This,
                                                    const WCHAR *pwszName,
                                                    VARIANT *pvarProperty) {
  (void)This;
  (void)pwszName;
  if (pvarProperty)
    VariantInit(pvarProperty);
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Plugin_SetProperty(
    IWMPPluginUI *This, const WCHAR *pwszName, const VARIANT *pvarProperty) {
  (void)This;
  (void)pwszName;
  (void)pvarProperty;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Plugin_TranslateAccelerator(IWMPPluginUI *This,
                                                             LPMSG lpmsg) {
  (void)This;
  (void)lpmsg;
  return S_FALSE;
}

static IWMPPluginUIVtbl g_PluginVtbl = {Plugin_QueryInterface,
                                        Plugin_AddRef,
                                        Plugin_Release,
                                        Plugin_SetCore,
                                        Plugin_Create,
                                        Plugin_Destroy,
                                        Plugin_DisplayPropertyPage,
                                        Plugin_GetProperty,
                                        Plugin_SetProperty,
                                        Plugin_TranslateAccelerator};

HRESULT WmpSmtcPlugin_CreateInstance(REFIID riid, void **ppvObject) {
  if (!ppvObject)
    return E_POINTER;
  *ppvObject = NULL;

  WmpSmtcPlugin *self = (WmpSmtcPlugin *)HeapAlloc(
      GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(WmpSmtcPlugin));
  if (!self)
    return E_OUTOFMEMORY;

  self->pluginIface.lpVtbl = &g_PluginVtbl;
  self->eventsIface.lpVtbl = &g_EventsVtbl;
  self->refCount = 1;
  self->lastPlayState = wmppsUndefined;

  DllAddRef();

  HRESULT hr = IWMPPluginUI_QueryInterface(&self->pluginIface, riid, ppvObject);
  IWMPPluginUI_Release(&self->pluginIface);
  return hr;
}
