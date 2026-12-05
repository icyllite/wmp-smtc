#include <SystemMediaTransportControlsInterop.h>
#include <roapi.h>
#include <shcore.h>
#include <shlwapi.h>
#include <wchar.h>
#include <windows.h>
#include <windows.media.h>
#include <windows.storage.streams.h>
#include <winstring.h>

#include "smtc_bridge.h"

// {94ea2b94-e9cc-49e0-c0ff-ee64ca8f5b90}
static const IID IID_IAgileObject_Local = {
    0x94ea2b94,
    0xe9cc,
    0x49e0,
    {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};

#define HNS_PER_SECOND 10000000LL

typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControls ISmtc;
typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControls2 ISmtc2;
typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControlsDisplayUpdater
    ISmtcDisplayUpdater;
typedef __x_ABI_CWindows_CMedia_CIMusicDisplayProperties IMusicProps;
typedef __x_ABI_CWindows_CMedia_CIMusicDisplayProperties2 IMusicProps2;
typedef __x_ABI_CWindows_CMedia_CIVideoDisplayProperties IVideoProps;
typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControlsTimelineProperties
    ISmtcTimeline;
typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControlsButtonPressedEventArgs
    IButtonArgs;
typedef __x_ABI_CWindows_CMedia_CIPlaybackPositionChangeRequestedEventArgs
    ISeekArgs;
typedef __x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStream IRas;
typedef __x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStreamReference
    IRasRef;
typedef __x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStreamReferenceStatics
    IRasRefStatics;

typedef __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CSystemMediaTransportControlsButtonPressedEventArgs
    IButtonHandler;
typedef __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CPlaybackPositionChangeRequestedEventArgs
    ISeekHandler;

// event handler

typedef struct ButtonPressedHandler {
  IButtonHandler iface;
  volatile LONG refCount;
  SmtcBridge *bridge;
} ButtonPressedHandler;

typedef struct SeekRequestedHandler {
  ISeekHandler iface;
  volatile LONG refCount;
  SmtcBridge *bridge;
} SeekRequestedHandler;

struct SmtcBridge {
  BOOL roInitialized;
  HWND hwndNotify;
  UINT msgCommand;

  ISmtc *smtc;
  ISmtc2 *smtc2;
  ISmtcDisplayUpdater *updater;

  ButtonPressedHandler *buttonHandler;
  SeekRequestedHandler *seekHandler;
  EventRegistrationToken buttonToken;
  EventRegistrationToken seekToken;

  CRITICAL_SECTION seekLock;
  double pendingSeekSec;

  wchar_t lastThumbPath[MAX_PATH];
  IRasRef *lastThumbRef;
};

// hstring helper

static HRESULT MakeHStringRef(const wchar_t *str, HSTRING *outStr,
                              HSTRING_HEADER *header) {
  const wchar_t *s = str ? str : L"";
  UINT32 len = (UINT32)wcslen(s);
  return WindowsCreateStringReference(s, len, header, outStr);
}

// buttonpressed helper

static HRESULT STDMETHODCALLTYPE ButtonHandler_QueryInterface(
    IButtonHandler *This, REFIID riid, void **ppvObject) {
  if (!ppvObject)
    return E_POINTER;
  *ppvObject = NULL;

  if (IsEqualIID(riid, &IID_IUnknown) ||
      IsEqualIID(riid, &IID_IAgileObject_Local) ||
      IsEqualIID(
          riid,
          &IID___FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CSystemMediaTransportControlsButtonPressedEventArgs)) {
    *ppvObject = This;
    This->lpVtbl->AddRef(This);
    return S_OK;
  }
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE ButtonHandler_AddRef(IButtonHandler *This) {
  ButtonPressedHandler *self = (ButtonPressedHandler *)This;
  return (ULONG)InterlockedIncrement(&self->refCount);
}

static ULONG STDMETHODCALLTYPE ButtonHandler_Release(IButtonHandler *This) {
  ButtonPressedHandler *self = (ButtonPressedHandler *)This;
  ULONG count = (ULONG)InterlockedDecrement(&self->refCount);
  if (count == 0) {
    HeapFree(GetProcessHeap(), 0, self);
  }
  return count;
}

static HRESULT STDMETHODCALLTYPE ButtonHandler_Invoke(IButtonHandler *This,
                                                      ISmtc *sender,
                                                      IButtonArgs *args) {
  (void)sender;
  ButtonPressedHandler *self = (ButtonPressedHandler *)This;
  if (!self->bridge || !args)
    return S_OK;

  __x_ABI_CWindows_CMedia_CSystemMediaTransportControlsButton btn;
  if (SUCCEEDED(args->lpVtbl->get_Button(args, &btn))) {
    SmtcCommand cmd = 0;
    switch (btn) {
    case SystemMediaTransportControlsButton_Play:
      cmd = SMTC_CMD_PLAY;
      break;
    case SystemMediaTransportControlsButton_Pause:
      cmd = SMTC_CMD_PAUSE;
      break;
    case SystemMediaTransportControlsButton_Stop:
      cmd = SMTC_CMD_STOP;
      break;
    case SystemMediaTransportControlsButton_Next:
      cmd = SMTC_CMD_NEXT;
      break;
    case SystemMediaTransportControlsButton_Previous:
      cmd = SMTC_CMD_PREVIOUS;
      break;
    default:
      break;
    }
    if (cmd != 0 && self->bridge->hwndNotify) {
      PostMessageW(self->bridge->hwndNotify, self->bridge->msgCommand,
                   (WPARAM)cmd, 0);
    }
  }
  return S_OK;
}

static __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CSystemMediaTransportControlsButtonPressedEventArgsVtbl
    g_ButtonHandlerVtbl = {ButtonHandler_QueryInterface, ButtonHandler_AddRef,
                           ButtonHandler_Release, ButtonHandler_Invoke};

// playbackpositionvhangerequested helper

static HRESULT STDMETHODCALLTYPE SeekHandler_QueryInterface(ISeekHandler *This,
                                                            REFIID riid,
                                                            void **ppvObject) {
  if (!ppvObject)
    return E_POINTER;
  *ppvObject = NULL;

  if (IsEqualIID(riid, &IID_IUnknown) ||
      IsEqualIID(riid, &IID_IAgileObject_Local) ||
      IsEqualIID(
          riid,
          &IID___FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CPlaybackPositionChangeRequestedEventArgs)) {
    *ppvObject = This;
    This->lpVtbl->AddRef(This);
    return S_OK;
  }
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE SeekHandler_AddRef(ISeekHandler *This) {
  SeekRequestedHandler *self = (SeekRequestedHandler *)This;
  return (ULONG)InterlockedIncrement(&self->refCount);
}

static ULONG STDMETHODCALLTYPE SeekHandler_Release(ISeekHandler *This) {
  SeekRequestedHandler *self = (SeekRequestedHandler *)This;
  ULONG count = (ULONG)InterlockedDecrement(&self->refCount);
  if (count == 0) {
    HeapFree(GetProcessHeap(), 0, self);
  }
  return count;
}

static HRESULT STDMETHODCALLTYPE SeekHandler_Invoke(ISeekHandler *This,
                                                    ISmtc *sender,
                                                    ISeekArgs *args) {
  (void)sender;
  SeekRequestedHandler *self = (SeekRequestedHandler *)This;
  if (!self->bridge || !args)
    return S_OK;

  __x_ABI_CWindows_CFoundation_CTimeSpan pos;
  if (SUCCEEDED(args->lpVtbl->get_RequestedPlaybackPosition(args, &pos))) {
    double sec = (double)pos.Duration / (double)HNS_PER_SECOND;
    if (sec < 0.0)
      sec = 0.0;

    EnterCriticalSection(&self->bridge->seekLock);
    self->bridge->pendingSeekSec = sec;
    LeaveCriticalSection(&self->bridge->seekLock);

    if (self->bridge->hwndNotify) {
      PostMessageW(self->bridge->hwndNotify, self->bridge->msgCommand,
                   (WPARAM)SMTC_CMD_SEEK, 0);
    }
  }
  return S_OK;
}

static __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CPlaybackPositionChangeRequestedEventArgsVtbl
    g_SeekHandlerVtbl = {SeekHandler_QueryInterface, SeekHandler_AddRef,
                         SeekHandler_Release, SeekHandler_Invoke};

// thumbnail loder

static IRasRef *LoadThumbnailFromFile(const wchar_t *path) {
  if (!path || path[0] == L'\0')
    return NULL;

  HANDLE hFile = CreateFileW(
      path, GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (hFile == INVALID_HANDLE_VALUE) {
    return NULL;
  }

  LARGE_INTEGER fileSize;
  if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart <= 0 ||
      fileSize.QuadPart > 16 * 1024 * 1024) {
    CloseHandle(hFile);
    return NULL;
  }

  DWORD cbSize = (DWORD)fileSize.QuadPart;
  BYTE *buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, cbSize);
  if (!buf) {
    CloseHandle(hFile);
    return NULL;
  }

  DWORD cbRead = 0;
  BOOL ok = ReadFile(hFile, buf, cbSize, &cbRead, NULL);
  CloseHandle(hFile);
  if (!ok || cbRead == 0) {
    HeapFree(GetProcessHeap(), 0, buf);
    return NULL;
  }

  IStream *pStream = SHCreateMemStream(buf, cbRead);
  HeapFree(GetProcessHeap(), 0, buf);
  if (!pStream) {
    return NULL;
  }

  IRas *pRas = NULL;
  HRESULT hr = CreateRandomAccessStreamOverStream(
      pStream, BSOS_DEFAULT,
      &IID___x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStream,
      (void **)&pRas);
  pStream->lpVtbl->Release(pStream);
  if (FAILED(hr) || !pRas) {
    return NULL;
  }

  HSTRING hClass = NULL;
  HSTRING_HEADER header;
  hr = MakeHStringRef(
      RuntimeClass_Windows_Storage_Streams_RandomAccessStreamReference, &hClass,
      &header);
  if (FAILED(hr)) {
    pRas->lpVtbl->Release(pRas);
    return NULL;
  }

  IRasRefStatics *pStatics = NULL;
  hr = RoGetActivationFactory(
      hClass,
      &IID___x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStreamReferenceStatics,
      (void **)&pStatics);
  if (FAILED(hr) || !pStatics) {
    pRas->lpVtbl->Release(pRas);
    return NULL;
  }

  IRasRef *pRef = NULL;
  pStatics->lpVtbl->CreateFromStream(pStatics, pRas, &pRef);

  pStatics->lpVtbl->Release(pStatics);
  pRas->lpVtbl->Release(pRas);
  return pRef;
}

// pub apis

SmtcBridge *SmtcBridge_Create(HWND hwndNotify, UINT msgCommand,
                              HWND hwndSmtcOwner) {
  if (!hwndSmtcOwner)
    return NULL;

  SmtcBridge *bridge = (SmtcBridge *)HeapAlloc(
      GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(SmtcBridge));
  if (!bridge)
    return NULL;

  bridge->hwndNotify = hwndNotify;
  bridge->msgCommand = msgCommand;
  bridge->pendingSeekSec = -1.0;
  InitializeCriticalSection(&bridge->seekLock);

  HRESULT hrRo = RoInitialize(RO_INIT_MULTITHREADED);
  if (hrRo == S_OK || hrRo == S_FALSE) {
    bridge->roInitialized = TRUE;
  } else if (hrRo != RPC_E_CHANGED_MODE) {
    SmtcBridge_Destroy(bridge);
    return NULL;
  }

  HSTRING hClass = NULL;
  HSTRING_HEADER header;
  HRESULT hr =
      MakeHStringRef(RuntimeClass_Windows_Media_SystemMediaTransportControls,
                     &hClass, &header);
  if (FAILED(hr)) {
    SmtcBridge_Destroy(bridge);
    return NULL;
  }

  ISystemMediaTransportControlsInterop *pInterop = NULL;
  hr = RoGetActivationFactory(hClass, &IID_ISystemMediaTransportControlsInterop,
                              (void **)&pInterop);
  if (FAILED(hr) || !pInterop) {
    OutputDebugStringW(L"[wmp_smtc] RoGetActivationFactory(SMTC) failed\n");
    SmtcBridge_Destroy(bridge);
    return NULL;
  }

  hr = ISystemMediaTransportControlsInterop_GetForWindow(
      pInterop, hwndSmtcOwner,
      &IID___x_ABI_CWindows_CMedia_CISystemMediaTransportControls,
      (void **)&bridge->smtc);
  ISystemMediaTransportControlsInterop_Release(pInterop);

  if (FAILED(hr) || !bridge->smtc) {
    OutputDebugStringW(L"[wmp_smtc] GetForWindow failed\n");
    SmtcBridge_Destroy(bridge);
    return NULL;
  }

  bridge->smtc->lpVtbl->get_DisplayUpdater(bridge->smtc, &bridge->updater);
  bridge->smtc->lpVtbl->QueryInterface(
      bridge->smtc,
      &IID___x_ABI_CWindows_CMedia_CISystemMediaTransportControls2,
      (void **)&bridge->smtc2);

  bridge->buttonHandler = (ButtonPressedHandler *)HeapAlloc(
      GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(ButtonPressedHandler));
  if (bridge->buttonHandler) {
    bridge->buttonHandler->iface.lpVtbl = &g_ButtonHandlerVtbl;
    bridge->buttonHandler->refCount = 1;
    bridge->buttonHandler->bridge = bridge;
    bridge->smtc->lpVtbl->add_ButtonPressed(
        bridge->smtc, &bridge->buttonHandler->iface, &bridge->buttonToken);
  }

  if (bridge->smtc2) {
    bridge->seekHandler = (SeekRequestedHandler *)HeapAlloc(
        GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(SeekRequestedHandler));
    if (bridge->seekHandler) {
      bridge->seekHandler->iface.lpVtbl = &g_SeekHandlerVtbl;
      bridge->seekHandler->refCount = 1;
      bridge->seekHandler->bridge = bridge;
      bridge->smtc2->lpVtbl->add_PlaybackPositionChangeRequested(
          bridge->smtc2, &bridge->seekHandler->iface, &bridge->seekToken);
    }
  }

  return bridge;
}

void SmtcBridge_Destroy(SmtcBridge *bridge) {
  if (!bridge)
    return;

  if (bridge->smtc) {
    if (bridge->buttonToken.value != 0) {
      bridge->smtc->lpVtbl->remove_ButtonPressed(bridge->smtc,
                                                 bridge->buttonToken);
    }
    bridge->smtc->lpVtbl->put_IsEnabled(bridge->smtc, FALSE);
  }

  if (bridge->smtc2 && bridge->seekToken.value != 0) {
    bridge->smtc2->lpVtbl->remove_PlaybackPositionChangeRequested(
        bridge->smtc2, bridge->seekToken);
  }

  if (bridge->buttonHandler) {
    bridge->buttonHandler->bridge = NULL;
    bridge->buttonHandler->iface.lpVtbl->Release(&bridge->buttonHandler->iface);
    bridge->buttonHandler = NULL;
  }

  if (bridge->seekHandler) {
    bridge->seekHandler->bridge = NULL;
    bridge->seekHandler->iface.lpVtbl->Release(&bridge->seekHandler->iface);
    bridge->seekHandler = NULL;
  }

  if (bridge->lastThumbRef) {
    bridge->lastThumbRef->lpVtbl->Release(bridge->lastThumbRef);
    bridge->lastThumbRef = NULL;
  }

  if (bridge->updater) {
    bridge->updater->lpVtbl->Release(bridge->updater);
    bridge->updater = NULL;
  }

  if (bridge->smtc2) {
    bridge->smtc2->lpVtbl->Release(bridge->smtc2);
    bridge->smtc2 = NULL;
  }

  if (bridge->smtc) {
    bridge->smtc->lpVtbl->Release(bridge->smtc);
    bridge->smtc = NULL;
  }

  DeleteCriticalSection(&bridge->seekLock);

  if (bridge->roInitialized) {
    RoUninitialize();
    bridge->roInitialized = FALSE;
  }

  HeapFree(GetProcessHeap(), 0, bridge);
}

static __x_ABI_CWindows_CMedia_CMediaPlaybackStatus
MapSmtcStatus(SmtcPlaybackState st) {
  switch (st) {
  case SMTC_STATE_PLAYING:
    return MediaPlaybackStatus_Playing;
  case SMTC_STATE_PAUSED:
    return MediaPlaybackStatus_Paused;
  case SMTC_STATE_STOPPED:
    return MediaPlaybackStatus_Stopped;
  case SMTC_STATE_CHANGING:
    return MediaPlaybackStatus_Changing;
  case SMTC_STATE_CLOSED:
  default:
    return MediaPlaybackStatus_Closed;
  }
}

void SmtcBridge_UpdateTimeline(SmtcBridge *bridge, double position_sec,
                               double duration_sec) {
  if (!bridge || !bridge->smtc2)
    return;
  if (duration_sec <= 0.0)
    return;

  if (position_sec < 0.0)
    position_sec = 0.0;
  if (position_sec > duration_sec)
    position_sec = duration_sec;

  HSTRING hClass = NULL;
  HSTRING_HEADER header;
  if (FAILED(MakeHStringRef(
          L"Windows.Media.SystemMediaTransportControlsTimelineProperties",
          &hClass, &header))) {
    return;
  }

  IInspectable *pInsp = NULL;
  if (FAILED(RoActivateInstance(hClass, &pInsp)) || !pInsp) {
    return;
  }

  ISmtcTimeline *pTimeline = NULL;
  HRESULT hr = pInsp->lpVtbl->QueryInterface(
      pInsp,
      &IID___x_ABI_CWindows_CMedia_CISystemMediaTransportControlsTimelineProperties,
      (void **)&pTimeline);
  pInsp->lpVtbl->Release(pInsp);

  if (FAILED(hr) || !pTimeline) {
    return;
  }

  __x_ABI_CWindows_CFoundation_CTimeSpan tsZero = {0};
  __x_ABI_CWindows_CFoundation_CTimeSpan tsEnd = {
      (INT64)(duration_sec * (double)HNS_PER_SECOND)};
  __x_ABI_CWindows_CFoundation_CTimeSpan tsPos = {
      (INT64)(position_sec * (double)HNS_PER_SECOND)};

  pTimeline->lpVtbl->put_StartTime(pTimeline, tsZero);
  pTimeline->lpVtbl->put_MinSeekTime(pTimeline, tsZero);
  pTimeline->lpVtbl->put_EndTime(pTimeline, tsEnd);
  pTimeline->lpVtbl->put_MaxSeekTime(pTimeline, tsEnd);
  pTimeline->lpVtbl->put_Position(pTimeline, tsPos);

  bridge->smtc2->lpVtbl->UpdateTimelineProperties(bridge->smtc2, pTimeline);
  pTimeline->lpVtbl->Release(pTimeline);
}

void SmtcBridge_Update(SmtcBridge *bridge, const SmtcMetadata *meta) {
  if (!bridge || !bridge->smtc || !meta)
    return;

  BOOL hasMedia =
      (meta->state != SMTC_STATE_CLOSED && meta->state != SMTC_STATE_STOPPED);

  bridge->smtc->lpVtbl->put_IsEnabled(bridge->smtc, TRUE);
  bridge->smtc->lpVtbl->put_IsPlayEnabled(bridge->smtc, TRUE);
  bridge->smtc->lpVtbl->put_IsPauseEnabled(bridge->smtc, (boolean)hasMedia);
  bridge->smtc->lpVtbl->put_IsStopEnabled(bridge->smtc, (boolean)hasMedia);
  bridge->smtc->lpVtbl->put_IsNextEnabled(bridge->smtc, TRUE);
  bridge->smtc->lpVtbl->put_IsPreviousEnabled(bridge->smtc, TRUE);
  bridge->smtc->lpVtbl->put_PlaybackStatus(bridge->smtc,
                                           MapSmtcStatus(meta->state));

  if (!hasMedia) {
    return;
  }

  if (bridge->updater) {
    __x_ABI_CWindows_CMedia_CMediaPlaybackType mediaType =
        MediaPlaybackType_Music;
    if (meta->kind == SMTC_MEDIA_VIDEO)
      mediaType = MediaPlaybackType_Video;
    else if (meta->kind == SMTC_MEDIA_IMAGE)
      mediaType = MediaPlaybackType_Image;

    bridge->updater->lpVtbl->put_Type(bridge->updater, mediaType);

    if (mediaType == MediaPlaybackType_Video) {
      IVideoProps *pVideo = NULL;
      if (SUCCEEDED(bridge->updater->lpVtbl->get_VideoProperties(
              bridge->updater, &pVideo)) &&
          pVideo) {
        HSTRING hTitle, hSub;
        HSTRING_HEADER hdrTitle, hdrSub;
        if (SUCCEEDED(MakeHStringRef(meta->title, &hTitle, &hdrTitle))) {
          pVideo->lpVtbl->put_Title(pVideo, hTitle);
        }
        if (SUCCEEDED(MakeHStringRef(meta->artist, &hSub, &hdrSub))) {
          pVideo->lpVtbl->put_Subtitle(pVideo, hSub);
        }
        pVideo->lpVtbl->Release(pVideo);
      }
    } else {
      IMusicProps *pMusic = NULL;
      if (SUCCEEDED(bridge->updater->lpVtbl->get_MusicProperties(
              bridge->updater, &pMusic)) &&
          pMusic) {
        HSTRING hTitle, hArtist, hAlbumArtist;
        HSTRING_HEADER hdrTitle, hdrArtist, hdrAlbumArtist;

        if (SUCCEEDED(MakeHStringRef(meta->title, &hTitle, &hdrTitle))) {
          pMusic->lpVtbl->put_Title(pMusic, hTitle);
        }
        if (SUCCEEDED(MakeHStringRef(meta->artist, &hArtist, &hdrArtist))) {
          pMusic->lpVtbl->put_Artist(pMusic, hArtist);
        }
        if (SUCCEEDED(MakeHStringRef(meta->album_artist, &hAlbumArtist,
                                     &hdrAlbumArtist))) {
          pMusic->lpVtbl->put_AlbumArtist(pMusic, hAlbumArtist);
        }

        IMusicProps2 *pMusic2 = NULL;
        if (SUCCEEDED(pMusic->lpVtbl->QueryInterface(
                pMusic, &IID___x_ABI_CWindows_CMedia_CIMusicDisplayProperties2,
                (void **)&pMusic2)) &&
            pMusic2) {
          HSTRING hAlbum;
          HSTRING_HEADER hdrAlbum;
          if (SUCCEEDED(MakeHStringRef(meta->album, &hAlbum, &hdrAlbum))) {
            pMusic2->lpVtbl->put_AlbumTitle(pMusic2, hAlbum);
          }
          pMusic2->lpVtbl->put_TrackNumber(pMusic2, meta->track_number);

          __FIVector_1_HSTRING *pGenres = NULL;
          if (SUCCEEDED(pMusic2->lpVtbl->get_Genres(pMusic2, &pGenres)) &&
              pGenres) {
            pGenres->lpVtbl->Clear(pGenres);
            if (meta->genre && meta->genre[0] != L'\0') {
              wchar_t genreCopy[512];
              wcsncpy_s(genreCopy, ARRAYSIZE(genreCopy), meta->genre,
                        _TRUNCATE);
              wchar_t *ctx = NULL;
              wchar_t *tok = wcstok_s(genreCopy, L";", &ctx);
              while (tok) {
                while (*tok == L' ' || *tok == L'\t')
                  tok++;
                size_t len = wcslen(tok);
                while (len > 0 &&
                       (tok[len - 1] == L' ' || tok[len - 1] == L'\t')) {
                  tok[--len] = L'\0';
                }
                if (len > 0) {
                  HSTRING hGenre = NULL;
                  HSTRING_HEADER hdrGenre;
                  if (SUCCEEDED(MakeHStringRef(tok, &hGenre, &hdrGenre))) {
                    pGenres->lpVtbl->Append(pGenres, hGenre);
                  }
                }
                tok = wcstok_s(NULL, L";", &ctx);
              }
            }
            pGenres->lpVtbl->Release(pGenres);
          }

          pMusic2->lpVtbl->Release(pMusic2);
        }
        pMusic->lpVtbl->Release(pMusic);
      }
    }

    const wchar_t *newThumb = meta->thumbnail_path ? meta->thumbnail_path : L"";
    if (_wcsicmp(newThumb, bridge->lastThumbPath) != 0) {
      wcsncpy_s(bridge->lastThumbPath, ARRAYSIZE(bridge->lastThumbPath),
                newThumb, _TRUNCATE);
      if (bridge->lastThumbRef) {
        bridge->lastThumbRef->lpVtbl->Release(bridge->lastThumbRef);
        bridge->lastThumbRef = NULL;
      }
      if (newThumb[0] != L'\0') {
        bridge->lastThumbRef = LoadThumbnailFromFile(newThumb);
      }
    }

    bridge->updater->lpVtbl->put_Thumbnail(bridge->updater,
                                           bridge->lastThumbRef);
    bridge->updater->lpVtbl->Update(bridge->updater);
  }

  SmtcBridge_UpdateTimeline(bridge, meta->position_sec, meta->duration_sec);
}

double SmtcBridge_ConsumePendingSeekSec(SmtcBridge *bridge) {
  if (!bridge)
    return -1.0;
  EnterCriticalSection(&bridge->seekLock);
  double sec = bridge->pendingSeekSec;
  bridge->pendingSeekSec = -1.0;
  LeaveCriticalSection(&bridge->seekLock);
  return sec;
}
