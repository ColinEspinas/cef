// Copyright (c) 2026 The Chromium Embedded Framework Authors. All rights
// reserved. Use of this source code is governed by a BSD-style license that
// can be found in the LICENSE file.
//
// Navi's own: what the action of an extension shows, read for the
// application, which draws the extensions' buttons itself. See
// include/navi/cef_navi_extension_actions.h.
//
// What an action shows is Chrome's own (ExtensionAction): the application is
// told through ExtensionActionDispatcher, which Chrome's toolbar follows too,
// and through the default icon of each action, which is read from the
// extension's files after it is first asked for.

#include "cef/include/navi/cef_navi_extension_actions.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/no_destructor.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "cef/libcef/browser/browser_host_base.h"
#include "cef/libcef/browser/thread_util.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/extension_action_dispatcher.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_action.h"
#include "extensions/browser/extension_action_manager.h"
#include "extensions/browser/extension_icon_image.h"
#include "extensions/browser/extension_registry.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"

namespace {

using extensions::ExtensionAction;
using extensions::ExtensionActionDispatcher;
using extensions::IconImage;

// Follows every action of every profile for the application, and the default
// icons of those it was asked about while they are read.
class Watcher : public ProfileManagerObserver, public IconImage::Observer {
 public:
  static Watcher* Get() {
    static base::NoDestructor<Watcher> watcher;
    return watcher.get();
  }

  Watcher() = default;
  Watcher(const Watcher&) = delete;
  Watcher& operator=(const Watcher&) = delete;

  void Observe(cef_navi_extension_action_changed_t changed, void* data) {
    changed_ = changed;
    data_ = data;
    if (watching_) {
      return;
    }
    ProfileManager* manager = g_browser_process->profile_manager();
    if (!manager) {
      return;
    }
    watching_ = true;
    manager_observation_.Observe(manager);
    for (Profile* profile : manager->GetLoadedProfiles()) {
      Watch(profile);
    }
  }

  // The icon `action` shows for `tab_id`, as Chrome's toolbar takes it
  // (ExtensionActionIconFactory): the one set for the tab, else the one a
  // declarative rule set, else the manifest's. The manifest's is read when
  // first asked for at a scale, and told as a change once read.
  gfx::Image IconOf(ExtensionAction* action, int tab_id) {
    gfx::Image icon = action->GetExplicitlySetIcon(tab_id);
    if (!icon.IsEmpty()) {
      return icon;
    }
    icon = action->GetDeclarativeIcon(tab_id);
    if (!icon.IsEmpty()) {
      return icon;
    }
    if (IconImage* image = action->default_icon_image()) {
      if (!icon_observations_.IsObservingSource(image)) {
        icon_observations_.AddObservation(image);
        icon_owners_[image] = action->extension_id();
      }
    }
    return action->GetDefaultIconImage();
  }

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override { Watch(profile); }
  void OnProfileManagerDestroying() override {
    manager_observation_.Reset();
  }

  // IconImage::Observer:
  void OnExtensionIconImageChanged(IconImage* image) override {
    auto owner = icon_owners_.find(image);
    if (owner != icon_owners_.end()) {
      Tell(owner->second);
    }
  }
  void OnExtensionIconImageDestroyed(IconImage* image) override {
    icon_owners_.erase(image);
    icon_observations_.RemoveObservation(image);
  }

 private:
  // The actions of one profile, its private profiles' with them: Chrome
  // shares their dispatcher.
  class DispatcherWatch : public ExtensionActionDispatcher::Observer {
   public:
    DispatcherWatch(Watcher* watcher, ExtensionActionDispatcher* dispatcher)
        : watcher_(watcher), dispatcher_(dispatcher) {
      dispatcher_->AddObserver(this);
    }
    DispatcherWatch(const DispatcherWatch&) = delete;
    DispatcherWatch& operator=(const DispatcherWatch&) = delete;
    ~DispatcherWatch() override {
      if (dispatcher_) {
        dispatcher_->RemoveObserver(this);
      }
    }

    ExtensionActionDispatcher* dispatcher() const { return dispatcher_; }

    // ExtensionActionDispatcher::Observer:
    void OnExtensionActionUpdated(
        ExtensionAction* extension_action,
        content::WebContents* web_contents,
        content::BrowserContext* browser_context) override {
      watcher_->Tell(extension_action->extension_id());
    }
    void OnShuttingDown() override {
      dispatcher_->RemoveObserver(this);
      dispatcher_ = nullptr;
      watcher_->Forget(this);
    }

   private:
    raw_ptr<Watcher> watcher_;
    raw_ptr<ExtensionActionDispatcher> dispatcher_;
  };

  void Watch(Profile* profile) {
    ExtensionActionDispatcher* dispatcher =
        ExtensionActionDispatcher::Get(profile);
    if (!dispatcher) {
      return;
    }
    for (const auto& watch : dispatchers_) {
      if (watch->dispatcher() == dispatcher) {
        return;
      }
    }
    dispatchers_.push_back(std::make_unique<DispatcherWatch>(this, dispatcher));
  }

  void Forget(DispatcherWatch* gone) {
    std::erase_if(dispatchers_,
                  [gone](const auto& watch) { return watch.get() == gone; });
  }

  void Tell(const std::string& extension_id) {
    if (changed_) {
      changed_(data_, extension_id.c_str());
    }
  }

  bool watching_ = false;
  cef_navi_extension_action_changed_t changed_ = nullptr;
  // The application's own, given back to it as it is.
  RAW_PTR_EXCLUSION void* data_ = nullptr;
  std::vector<std::unique_ptr<DispatcherWatch>> dispatchers_;
  std::map<IconImage*, std::string> icon_owners_;
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      manager_observation_{this};
  base::ScopedMultiSourceObservation<IconImage, IconImage::Observer>
      icon_observations_{this};
};

// A copy of `text` the caller releases with std::free.
char* Copied(const std::string& text) {
  char* copy = static_cast<char*>(std::malloc(text.size() + 1));
  std::memcpy(copy, text.c_str(), text.size() + 1);
  return copy;
}

uint32_t Argb(SkColor color) {
  return static_cast<uint32_t>(color);
}

}  // namespace

CEF_EXPORT void cef_navi_extension_actions_observe(
    cef_navi_extension_action_changed_t changed,
    void* data) {
  CEF_REQUIRE_UIT_RETURN_VOID();
  Watcher::Get()->Observe(changed, data);
}

CEF_EXPORT int cef_navi_extension_action_get(
    int browser_id,
    const char* extension_id,
    float scale,
    cef_navi_extension_action_t* action) {
  if (!action || action->size < sizeof(cef_navi_extension_action_t) ||
      !extension_id) {
    return 0;
  }
  const size_t size = action->size;
  std::memset(action, 0, sizeof(cef_navi_extension_action_t));
  action->size = size;
  CEF_REQUIRE_UIT_RETURN(0);

  // The tab's profile and the tab as extensions know it; for every tab, the
  // first profile the extension is on in.
  content::BrowserContext* context = nullptr;
  int tab_id = ExtensionAction::kDefaultTabId;
  if (browser_id > 0) {
    CefRefPtr<CefBrowserHostBase> browser =
        CefBrowserHostBase::GetBrowserForBrowserId(browser_id);
    content::WebContents* contents =
        browser ? browser->GetWebContents() : nullptr;
    if (!contents) {
      return 0;
    }
    context = contents->GetBrowserContext();
    tab_id = extensions::ExtensionTabUtil::GetTabId(contents);
  }
  const extensions::Extension* extension = nullptr;
  if (context) {
    extension = extensions::ExtensionRegistry::Get(context)
                    ->enabled_extensions()
                    .GetByID(extension_id);
  } else if (ProfileManager* manager = g_browser_process->profile_manager()) {
    for (Profile* profile : manager->GetLoadedProfiles()) {
      extension = extensions::ExtensionRegistry::Get(profile)
                      ->enabled_extensions()
                      .GetByID(extension_id);
      if (extension) {
        context = profile;
        break;
      }
    }
  }
  if (!extension) {
    return 0;
  }
  ExtensionAction* extension_action =
      extensions::ExtensionActionManager::Get(context)->GetExtensionAction(
          *extension);
  if (!extension_action) {
    return 0;
  }

  action->title = Copied(extension_action->GetTitle(tab_id));
  action->badge_text = Copied(extension_action->GetDisplayBadgeText(tab_id));
  action->badge_background_color =
      Argb(extension_action->GetBadgeBackgroundColor(tab_id));
  action->badge_text_color = Argb(extension_action->GetBadgeTextColor(tab_id));
  action->enabled = extension_action->GetIsVisible(tab_id) ? 1 : 0;

  const gfx::Image icon = Watcher::Get()->IconOf(extension_action, tab_id);
  if (!icon.IsEmpty()) {
    const gfx::ImageSkiaRep& rep =
        icon.AsImageSkia().GetRepresentation(scale > 0 ? scale : 1.0f);
    if (!rep.is_null()) {
      std::optional<std::vector<uint8_t>> png =
          gfx::PNGCodec::EncodeBGRASkBitmap(rep.GetBitmap(),
                                            /*discard_transparency=*/false);
      if (png && !png->empty()) {
        action->icon_png =
            static_cast<unsigned char*>(std::malloc(png->size()));
        std::memcpy(action->icon_png, png->data(), png->size());
        action->icon_png_size = png->size();
      }
    }
  }
  return 1;
}

CEF_EXPORT void cef_navi_extension_action_clear(
    cef_navi_extension_action_t* action) {
  if (!action) {
    return;
  }
  std::free(action->title);
  std::free(action->badge_text);
  std::free(action->icon_png);
  const size_t size = action->size;
  std::memset(action, 0, sizeof(cef_navi_extension_action_t));
  action->size = size;
}
