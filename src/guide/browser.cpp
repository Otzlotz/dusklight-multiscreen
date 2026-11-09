// In-app browser for grabbing a guide page: a WebView overlay on the game activity, hosted by
// the GuideBrowser class in the mod's DEX (see java/). The JNI plumbing lives in jni_bridge.cpp.
#include "dusk/guide/browser.hpp"

#ifdef __ANDROID__
#include "../jni_bridge.hpp"
#endif

namespace dusk::guide {

#ifdef __ANDROID__
bool browser_available() {
    return dsc::jni::is_bootstrapped();
}

bool open_browser(const char* url) {
    return dsc::jni::open_guide_browser(url != nullptr ? url : kDefaultGuideUrl);
}
#else
// Desktop: no WebView overlay yet. Guides still import from browser-saved pages dropped into
// the guides/import folder; the panel button stays disabled.
bool browser_available() {
    return false;
}

bool open_browser(const char*) {
    return false;
}
#endif

}  // namespace dusk::guide
