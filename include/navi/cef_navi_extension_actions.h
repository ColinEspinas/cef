// Copyright (c) 2026 The Chromium Embedded Framework Authors. All rights
// reserved. Use of this source code is governed by a BSD-style license that
// can be found in the LICENSE file.
//
// Navi's own: what the action of an extension shows, as Chrome draws it on
// the extension's button in its toolbar. An extension changes its icon, its
// badge and its title as it goes, for a tab or for every tab
// (`chrome.action.setIcon`, `setBadgeText`, `setTitle`...): an application
// that draws the extensions' buttons itself reads them here, and is told
// when they change.
//
// These are plain C functions, outside CEF's translated API and its API hash:
// the `cef` crates of Rust carry bindings generated from CEF's own headers,
// and an application finds these by name in the library (`dlsym`,
// `GetProcAddress`), as one CEF without them is told apart by their absence.
// Every function is called on the browser process's UI thread, once CEF is
// initialized.

#ifndef CEF_INCLUDE_NAVI_CEF_NAVI_EXTENSION_ACTIONS_H_
#define CEF_INCLUDE_NAVI_CEF_NAVI_EXTENSION_ACTIONS_H_
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "include/internal/cef_export.h"

#ifdef __cplusplus
extern "C" {
#endif

///
/// What the action of an extension shows for a tab. What is not set for the
/// tab is what is set for every tab, and then what the manifest says.
///
typedef struct _cef_navi_extension_action_t {
  ///
  /// Size of this structure, set by the caller.
  ///
  size_t size;

  ///
  /// The action's title, as UTF-8: what a tooltip on its button says.
  ///
  char* title;

  ///
  /// The badge's text, as UTF-8: empty for no badge. A few characters.
  ///
  char* badge_text;

  ///
  /// The badge's colour, as ARGB: 0 when the extension set none, and the
  /// application's own is to be used.
  ///
  uint32_t badge_background_color;

  ///
  /// The colour of the badge's text, as ARGB: 0 when the extension set none,
  /// and one that reads on the badge's colour is to be used.
  ///
  uint32_t badge_text_color;

  ///
  /// 1 when the action is on for the tab, 0 when the extension turned it off
  /// there: its button is then drawn faint, as Chrome draws it.
  ///
  int enabled;

  ///
  /// The icon, as PNG, at the scale asked for: what the extension set for the
  /// tab, or for every tab, or its manifest's. NULL while the manifest's icon
  /// is being read: a change is told once it is read.
  ///
  unsigned char* icon_png;
  size_t icon_png_size;
} cef_navi_extension_action_t;

///
/// Called when what the action of the extension `extension_id` shows may have
/// changed, for one tab or for all: its icon (once read too), badge, title or
/// whether it is on.
///
typedef void (*cef_navi_extension_action_changed_t)(void* data,
                                                    const char* extension_id);

///
/// Calls `changed` with `data` whenever what the action of an extension shows
/// may have changed, in every profile, from now on. A later call takes the
/// place of the one before; NULL stops it.
///
CEF_EXPORT void cef_navi_extension_actions_observe(
    cef_navi_extension_action_changed_t changed,
    void* data);

///
/// Fills `action` with what the action of the extension `extension_id` shows
/// in the browser `browser_id` (`CefBrowser::GetIdentifier`), or for every tab
/// when it is 0, its icon at `scale` (1 or 2). Returns 1, or 0 when there is
/// no such browser, or the extension is not on in its profile, or has no
/// action. What it fills is released with
/// `cef_navi_extension_action_clear`.
///
CEF_EXPORT int cef_navi_extension_action_get(
    int browser_id,
    const char* extension_id,
    float scale,
    cef_navi_extension_action_t* action);

///
/// Releases what `cef_navi_extension_action_get` filled `action` with.
///
CEF_EXPORT void cef_navi_extension_action_clear(
    cef_navi_extension_action_t* action);

#ifdef __cplusplus
}
#endif

#endif  // CEF_INCLUDE_NAVI_CEF_NAVI_EXTENSION_ACTIONS_H_
