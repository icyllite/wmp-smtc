#ifndef WMP_SMTC_BRIDGE_H
#define WMP_SMTC_BRIDGE_H

#include <windows.h>

typedef struct SmtcBridge SmtcBridge;

typedef enum SmtcPlaybackState {
  SMTC_STATE_CLOSED = 0,
  SMTC_STATE_STOPPED,
  SMTC_STATE_PAUSED,
  SMTC_STATE_PLAYING,
  SMTC_STATE_CHANGING
} SmtcPlaybackState;

typedef enum SmtcMediaKind {
  SMTC_MEDIA_UNKNOWN = 0,
  SMTC_MEDIA_MUSIC,
  SMTC_MEDIA_VIDEO,
  SMTC_MEDIA_IMAGE
} SmtcMediaKind;

typedef enum SmtcCommand {
  SMTC_CMD_PLAY = 1,
  SMTC_CMD_PAUSE,
  SMTC_CMD_STOP,
  SMTC_CMD_NEXT,
  SMTC_CMD_PREVIOUS,
  SMTC_CMD_SEEK
} SmtcCommand;

typedef struct SmtcMetadata {
  SmtcPlaybackState state;
  SmtcMediaKind kind;
  const wchar_t *title;
  const wchar_t *artist;
  const wchar_t *album;
  const wchar_t *album_artist;
  const wchar_t *genre;
  UINT32 track_number;
  double duration_sec;
  double position_sec;
  const wchar_t *thumbnail_path;
} SmtcMetadata;

SmtcBridge *SmtcBridge_Create(HWND hwndNotify, UINT msgCommand,
                              HWND hwndSmtcOwner);
void SmtcBridge_Destroy(SmtcBridge *bridge);
void SmtcBridge_Update(SmtcBridge *bridge, const SmtcMetadata *meta);
void SmtcBridge_UpdateTimeline(SmtcBridge *bridge, double position_sec,
                               double duration_sec);
double SmtcBridge_ConsumePendingSeekSec(SmtcBridge *bridge);

#endif /* WMP_SMTC_BRIDGE_H */
