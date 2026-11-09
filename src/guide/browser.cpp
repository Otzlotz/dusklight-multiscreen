// In-app browser for grabbing a guide page. The original Android companion had one; there is none
// on desktop.
#include "dusk/guide/browser.hpp"

namespace dusk::guide {

// No in-app browser. Guides still import from browser-saved pages dropped into
// the guides/import folder; the panel button stays disabled.
bool browser_available() {
    return false;
}

bool open_browser(const char*) {
    return false;
}

}  // namespace dusk::guide
