// Copyright (c) 2026 The Chromium Embedded Framework Authors. All rights
// reserved. Use of this source code is governed by a BSD-style license that
// can be found in the LICENSE file.
//
// Navi's own: the passkeys a page asks for while its login field is used,
// for an application that lists them itself. See
// include/navi/cef_navi_passkeys.h.
//
// Chrome keeps them for each frame in ChromeWebAuthnCredentialsDelegate, from
// where its password manager's popup reads them. This is another reader of
// the same, and nothing of the request is changed here.

#include "cef/include/navi/cef_navi_passkeys.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "cef/libcef/browser/browser_host_base.h"
#include "cef/libcef/browser/frame_host_impl.h"
#include "cef/libcef/browser/thread_util.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate_factory.h"
#include "components/password_manager/core/browser/passkey_credential.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace {

using password_manager::PasskeyCredential;

// Who is told that passkeys may have come, and the frames it is to be told
// of.
struct Observer {
  static Observer& Get() {
    static base::NoDestructor<Observer> observer;
    return *observer;
  }

  cef_navi_passkeys_changed_t changed = nullptr;
  // The application's own, given back to it as it is.
  RAW_PTR_EXCLUSION void* data = nullptr;
  // By the document's host, so that a frame that goes to another document
  // waits anew.
  std::set<content::GlobalRenderFrameHostToken> waiting;
};

// A frame is waited for as long as one of these is held. Chrome drops the
// callback that holds it without a call when the document goes.
class Waiting {
 public:
  explicit Waiting(content::GlobalRenderFrameHostToken host)
      : host_(std::move(host)) {
    Observer::Get().waiting.insert(host_);
  }
  Waiting(const Waiting&) = delete;
  Waiting& operator=(const Waiting&) = delete;
  ~Waiting() { Observer::Get().waiting.erase(host_); }

 private:
  const content::GlobalRenderFrameHostToken host_;
};

void PasskeysMayHaveCome(std::unique_ptr<Waiting> waiting,
                         int browser_id,
                         const std::string& frame_id) {
  // The application may ask again as it is told.
  waiting.reset();
  const Observer& observer = Observer::Get();
  if (observer.changed) {
    observer.changed(observer.data, browser_id, frame_id.c_str());
  }
}

content::RenderFrameHost* HostOf(int browser_id, const char* frame_id) {
  if (!frame_id) {
    return nullptr;
  }
  CefRefPtr<CefBrowserHostBase> browser =
      CefBrowserHostBase::GetBrowserForBrowserId(browser_id);
  if (!browser) {
    return nullptr;
  }
  CefRefPtr<CefFrame> frame = browser->GetFrameByIdentifier(frame_id);
  return frame ? static_cast<CefFrameHostImpl*>(frame.get())
                     ->GetRenderFrameHost()
               : nullptr;
}

ChromeWebAuthnCredentialsDelegate* DelegateOf(content::RenderFrameHost* host) {
  content::WebContents* contents =
      host ? content::WebContents::FromRenderFrameHost(host) : nullptr;
  return contents ? ChromeWebAuthnCredentialsDelegateFactory::GetFactory(
                        contents)
                        ->GetDelegateForFrame(host)
                  : nullptr;
}

std::string IdOf(const PasskeyCredential& passkey) {
  return base::Base64Encode(passkey.credential_id());
}

// A copy of `text` the caller releases with std::free.
char* Copied(const std::string& text) {
  char* copy = static_cast<char*>(std::malloc(text.size() + 1));
  std::memcpy(copy, text.c_str(), text.size() + 1);
  return copy;
}

}  // namespace

CEF_EXPORT void cef_navi_passkeys_observe(cef_navi_passkeys_changed_t changed,
                                          void* data) {
  CEF_REQUIRE_UIT_RETURN_VOID();
  Observer::Get().changed = changed;
  Observer::Get().data = data;
  // One list under the field, the application's.
  ChromePasswordManagerClient::SetPasskeysShownByEmbedder(changed != nullptr);
}

CEF_EXPORT int cef_navi_passkeys_get(int browser_id,
                                     const char* frame_id,
                                     cef_navi_passkey_t** passkeys,
                                     size_t* count) {
  if (!passkeys || !count) {
    return 0;
  }
  *passkeys = nullptr;
  *count = 0;
  CEF_REQUIRE_UIT_RETURN(0);

  content::RenderFrameHost* host = HostOf(browser_id, frame_id);
  ChromeWebAuthnCredentialsDelegate* delegate = DelegateOf(host);
  if (!delegate) {
    return 0;
  }
  const auto found = delegate->GetPasskeys();
  if (!found.has_value()) {
    const content::GlobalRenderFrameHostToken token =
        host->GetGlobalFrameToken();
    if (!Observer::Get().waiting.contains(token)) {
      delegate->RequestNotificationWhenPasskeysReady(base::BindOnce(
          &PasskeysMayHaveCome, std::make_unique<Waiting>(token), browser_id,
          std::string(frame_id)));
    }
    return 0;
  }

  std::vector<const PasskeyCredential*> shown;
  for (const PasskeyCredential& passkey : *found.value()) {
    // One the site said is gone, as Chrome's popup leaves it out.
    if (!passkey.hidden()) {
      shown.push_back(&passkey);
    }
  }
  if (shown.empty()) {
    return 1;
  }
  auto* list = static_cast<cef_navi_passkey_t*>(
      std::calloc(shown.size(), sizeof(cef_navi_passkey_t)));
  for (size_t i = 0; i < shown.size(); ++i) {
    // SAFETY: `list` holds as many as `shown`.
    cef_navi_passkey_t& one = UNSAFE_BUFFERS(list[i]);
    one.id = Copied(IdOf(*shown[i]));
    one.user_name = Copied(shown[i]->username());
    one.display_name = Copied(shown[i]->display_name());
    one.kept_in =
        Copied(base::UTF16ToUTF8(shown[i]->GetAuthenticatorLabel()));
  }
  *passkeys = list;
  *count = shown.size();
  return 1;
}

CEF_EXPORT void cef_navi_passkeys_free(cef_navi_passkey_t* passkeys,
                                       size_t count) {
  if (!passkeys) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    // SAFETY: the list and its count are those `cef_navi_passkeys_get` gave.
    cef_navi_passkey_t& one = UNSAFE_BUFFERS(passkeys[i]);
    std::free(one.id);
    std::free(one.user_name);
    std::free(one.display_name);
    std::free(one.kept_in);
  }
  std::free(passkeys);
}

CEF_EXPORT int cef_navi_passkeys_select(int browser_id,
                                        const char* frame_id,
                                        const char* passkey_id) {
  CEF_REQUIRE_UIT_RETURN(0);
  ChromeWebAuthnCredentialsDelegate* delegate =
      DelegateOf(HostOf(browser_id, frame_id));
  if (!delegate || !passkey_id) {
    return 0;
  }
  // Chrome takes a passkey the request does not have for a fault of its own,
  // and stops the program: the application's list may be of a request that
  // is over.
  const auto found = delegate->GetPasskeys();
  if (!found.has_value()) {
    return 0;
  }
  const std::string id = passkey_id;
  for (const PasskeyCredential& passkey : *found.value()) {
    if (!passkey.hidden() && IdOf(passkey) == id) {
      delegate->SelectPasskey(id, base::DoNothing());
      return 1;
    }
  }
  return 0;
}

CEF_EXPORT int cef_navi_passkeys_use_another_device(int browser_id,
                                                    const char* frame_id) {
  CEF_REQUIRE_UIT_RETURN(0);
  ChromeWebAuthnCredentialsDelegate* delegate =
      DelegateOf(HostOf(browser_id, frame_id));
  if (!delegate || !delegate->GetPasskeys().has_value()) {
    return 0;
  }
  delegate->LaunchSecurityKeyOrHybridFlow();
  return 1;
}
