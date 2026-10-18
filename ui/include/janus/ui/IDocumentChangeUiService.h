#pragma once

#include "janus/ui/janus_ui_export.h"

namespace janus::ui {

// Separate optional service: extending document protection must not change the
// existing IImageEditUiService vtable consumed by third-party plugins.
class JANUS_UI_API IDocumentChangeUiService {
public:
    virtual ~IDocumentChangeUiService() = default;

    // GUI thread only. Call before changing navigation, replacing/closing the
    // current image, or mutating its file on disk. A false result means cancel:
    // leave the document, navigation and files untouched. The confirmation may
    // save and run a nested event loop; after true, recheck the document/path and
    // operation assumptions before proceeding. Unrelated files need no prompt.
    virtual bool confirmDocumentChange() = 0;
};

} // namespace janus::ui
