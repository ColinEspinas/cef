// Copyright (c) 2026 The Chromium Embedded Framework Authors. All rights
// reserved. Use of this source code is governed by a BSD-style license that
// can be found in the LICENSE file.
//
// Navi's own: the passkeys a page asks for while its login field is used. A
// page says so with `navigator.credentials.get({mediation: "conditional"})`
// and `autocomplete="username webauthn"`; Chrome lists them under the field,
// in the popup of its password manager. An application that draws that list
// itself reads them here, and says which one the user chose. The page's
// request then goes on as in Chrome: the system asks for the finger or the
// code, and the page is given its answer.
//
// These are plain C functions, outside CEF's translated API and its API hash:
// see cef_navi_extension_actions.h. Every function is called on the browser
// process's UI thread, once CEF is initialized. A browser is named by
// `CefBrowser::GetIdentifier`, a frame by `CefFrame::GetIdentifier`, as UTF-8.

#ifndef CEF_INCLUDE_NAVI_CEF_NAVI_PASSKEYS_H_
#define CEF_INCLUDE_NAVI_CEF_NAVI_PASSKEYS_H_
#pragma once

#include <stddef.h>

#include "include/internal/cef_export.h"

#ifdef __cplusplus
extern "C" {
#endif

///
/// A passkey the page's request can be answered with. Texts are UTF-8.
///
typedef struct _cef_navi_passkey_t {
  ///
  /// Names the passkey to `cef_navi_passkeys_select`, for this request.
  ///
  char* id;

  ///
  /// The account's name, as the site gave it. May be empty.
  ///
  char* user_name;

  ///
  /// The name of the person, as the site gave it. Often empty: the system's
  /// keychain on macOS does not keep it.
  ///
  char* display_name;

  ///
  /// Where the passkey is kept, in words for the user, in Chromium's language
  /// ("From iCloud Keychain", "Windows Hello"...).
  ///
  char* kept_in;
} cef_navi_passkey_t;

///
/// Called when the passkeys a frame waits for may have come, or its request
/// ended, after `cef_navi_passkeys_get` returned 0 for it. Once for each such
/// answer: ask again to hear of the next.
///
typedef void (*cef_navi_passkeys_changed_t)(void* data,
                                            int browser_id,
                                            const char* frame_id);

///
/// Calls `changed` with `data` from now on, and keeps Chromium's own popup
/// from listing passkeys: the application does. A later call takes the place
/// of the one before; NULL stops it, and gives the popup its passkeys back.
///
CEF_EXPORT void cef_navi_passkeys_observe(cef_navi_passkeys_changed_t changed,
                                          void* data);

///
/// The passkeys that can answer the request the document of a frame has
/// waiting. Returns 1 when one waits, with `passkeys` and `count` filled:
/// none is an answer too, as a passkey of another device can still be used.
/// They are released with `cef_navi_passkeys_free`. Returns 0 when no request
/// waits, or its passkeys are still being looked for.
///
CEF_EXPORT int cef_navi_passkeys_get(int browser_id,
                                     const char* frame_id,
                                     cef_navi_passkey_t** passkeys,
                                     size_t* count);

///
/// Releases what `cef_navi_passkeys_get` gave.
///
CEF_EXPORT void cef_navi_passkeys_free(cef_navi_passkey_t* passkeys,
                                       size_t count);

///
/// Answers the request that waits in a frame with the passkey `passkey_id`,
/// which the user chose. Returns 0 when no request waits any more, or the
/// passkey is not one of its own.
///
CEF_EXPORT int cef_navi_passkeys_select(int browser_id,
                                        const char* frame_id,
                                        const char* passkey_id);

///
/// Has the request that waits in a frame answered with a passkey kept
/// elsewhere, on a phone or a security key: Chrome's own dialog opens over
/// the page. Returns 0 when no request waits any more.
///
CEF_EXPORT int cef_navi_passkeys_use_another_device(int browser_id,
                                                    const char* frame_id);

#ifdef __cplusplus
}
#endif

#endif  // CEF_INCLUDE_NAVI_CEF_NAVI_PASSKEYS_H_
