#pragma once

#include <QString>

namespace janus::uikit {

// Separate optional service: extending document protection must not change the
// existing IImageEditUiService vtable consumed by third-party plugins.
class IDocumentChangeUiService {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.IDocumentChangeUiService";

    virtual ~IDocumentChangeUiService() = default;

    // GUI thread only. Call before changing navigation, replacing/closing the
    // current image, or mutating its file on disk. A false result means cancel:
    // leave the document, navigation and files untouched. The confirmation may
    // save and run a nested event loop; after true, recheck the document/path and
    // operation assumptions before proceeding. Unrelated files need no prompt.
    virtual bool confirmDocumentChange() = 0;

    // B4-08:同上,并告诉确认框「将打开」的文件名(截图这类去向明确的切换)。
    // 追加在末尾、名字不同,旧插件的虚表位置不变;默认实现退回无去向的确认。
    virtual bool confirmDocumentChangeTo(const QString& targetName) {
        static_cast<void>(targetName);
        return confirmDocumentChange();
    }
};

} // namespace janus::uikit
