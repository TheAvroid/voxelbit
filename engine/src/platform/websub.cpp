// websub.cpp -- voxelbit-web.exe, the game browser's helper processes (platform/webpanel.h): Chromium runs its renderer,
// GPU and utility processes as copies of this exe, which only hands itself to CEF. Built beside v1.exe when external/cef is
// there (CMakeLists).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

#include "include/cef_app.h"
#include "include/cef_render_process_handler.h"
#include "include/cef_v8.h"

namespace {

// NO ADS ON YOUTUBE, THE RENDERER'S HALF (user 2026-12-19: "can you make my youtube have no ads with an addon?"; the
// network half, and why it is built in rather than an extension, is in webpanel.cpp). Run as each YouTube page's script
// context is made -- BEFORE the page's own scripts -- which is the only moment the ad data can be taken out of what the
// player reads: YouTube puts the ads in the same JSON as the video (adPlacements / playerAds / adSlots), both in the page
// (ytInitialPlayerResponse) and in each later /youtubei/v1/player fetch. With those keys gone the player has no ad to
// play. Ads that still arrive another way are caught by the skipper (muted, jumped to their end, skip button pressed),
// and ad boxes in the page are hidden by CSS. YouTube changes these names now and then; this is what breaks first.
const char *kYouTubeNoAds = R"JS((function () {
  if (window.__vbNoAds) return;
  window.__vbNoAds = true;
  var KEYS = ['adPlacements', 'adSlots', 'playerAds', 'adBreakHeartbeatParams'];
  function strip(o) {
    if (!o || typeof o !== 'object') return o;
    if (Array.isArray(o)) { for (var i = 0; i < o.length && i < 8; i++) strip(o[i]); return o; }
    for (var k = 0; k < KEYS.length; k++) if (KEYS[k] in o) delete o[KEYS[k]];
    if (o.playerResponse) strip(o.playerResponse);
    return o;
  }
  try {
    var parse = JSON.parse;
    JSON.parse = function () { var r = parse.apply(this, arguments); try { strip(r); } catch (e) {} return r; };
  } catch (e) {}
  try {
    var json = Response.prototype.json;
    Response.prototype.json = function () {
      return json.apply(this, arguments).then(function (r) { try { strip(r); } catch (e) {} return r; });
    };
  } catch (e) {}
  try {
    var ipr;
    Object.defineProperty(window, 'ytInitialPlayerResponse', {
      configurable: true, get: function () { return ipr; }, set: function (v) { ipr = strip(v); }
    });
  } catch (e) {}

  var CSS = '#masthead-ad, #player-ads, ytd-ad-slot-renderer, ytd-in-feed-ad-layout-renderer, ytd-banner-promo-renderer,' +
    ' ytd-statement-banner-renderer, ytd-promoted-sparkles-web-renderer, ytd-promoted-video-renderer,' +
    ' ytd-display-ad-renderer, ytd-compact-promoted-video-renderer, ytd-player-legacy-desktop-watch-ads-renderer,' +
    ' ytd-merch-shelf-renderer, ytd-rich-item-renderer:has(ytd-ad-slot-renderer),' +
    ' ytd-engagement-panel-section-list-renderer[target-id="engagement-panel-ads"],' +
    ' .ytp-ad-overlay-container, .ytp-ad-message-container { display: none !important; }';
  function addCss() {
    var root = document.head || document.documentElement;
    if (!root) { document.addEventListener('readystatechange', addCss, { once: true }); return; }
    if (document.getElementById('vb-noads')) return;
    var s = document.createElement('style');
    s.id = 'vb-noads';
    s.textContent = CSS;
    root.appendChild(s);
  }
  addCss();

  // THE SKIPPER: four times a second, cheap (one querySelector) when no ad is up. The viewer's own mute and speed are
  // put back when the ad ends -- only what the skipper changed is undone.
  var ours = null;   // {muted, rate} as they were before the skipper touched the video
  setInterval(function () {
    var p = document.querySelector('.html5-video-player');
    if (!p) return;
    var v = p.querySelector('video');
    if (p.classList.contains('ad-showing') || p.classList.contains('ad-interrupting')) {
      var b = p.querySelector('.ytp-skip-ad-button, .ytp-ad-skip-button, .ytp-ad-skip-button-modern');
      if (b) b.click();
      if (!v) return;
      if (!ours) ours = { muted: v.muted, rate: v.playbackRate };
      v.muted = true;
      if (isFinite(v.duration) && v.duration > 0 && v.currentTime < v.duration - 0.25) v.currentTime = v.duration - 0.1;
      else v.playbackRate = 16;
    } else if (ours && v) {
      v.muted = ours.muted;
      v.playbackRate = ours.rate;
      ours = null;
    }
  }, 250);
})();)JS";

bool isYouTube(const std::string &u) {
    const size_t s = u.find("://");
    if (s == std::string::npos) return false;
    const size_t h0 = s + 3, h1 = u.find_first_of("/:?#", h0);
    std::string host = u.substr(h0, h1 == std::string::npos ? std::string::npos : h1 - h0);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char *d : {"youtube.com", "youtube-nocookie.com"}) {
        const size_t n = std::strlen(d);
        if (host.size() >= n && host.compare(host.size() - n, n, d) == 0 && (host.size() == n || host[host.size() - n - 1] == '.'))
            return true;
    }
    return false;
}

class App : public CefApp, public CefRenderProcessHandler {
  public:
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override { return this; }
    void OnContextCreated(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, CefRefPtr<CefV8Context> context) override {
        if (!frame || !context) return;
        const std::string url = frame->GetURL().ToString();
        if (!isYouTube(url)) return;
        CefRefPtr<CefV8Value> ret;
        CefRefPtr<CefV8Exception> ex;
        context->Eval(kYouTubeNoAds, url, 0, ret, ex);   // (synchronous, in this context, before the page's first script)
    }
    IMPLEMENT_REFCOUNTING(App);
};

}  // namespace

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    CefMainArgs args(instance);
    // (the App only acts in renderer processes -- the GPU and utility processes never ask for a render handler)
    return CefExecuteProcess(args, new App, nullptr);
}
