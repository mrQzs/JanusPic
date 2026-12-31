#pragma once

#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/uikit/PinWindow.h"
#include "janus/uikit/VectorAnnotationDoc.h"
#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QString>

#include <climits>

namespace janus::base {
class IConfigStore;
}

namespace janus::uikit {

// Process-wide topmost pin window manager:
// - Spawns PinWindow instances from capture selection, system clipboard, or Screenshots Library
// - Guarantees FM-07 / F-C6 click-through recovery via unlockAllClickThrough()
// - Forwards viewer / library jump requests to host UI
class JANUS_UI_KIT_API PinWindowManager final : public QObject {
    Q_OBJECT
public:
    static constexpr int    kMaxActivePins    = 32;
    static constexpr qint64 kMaxPinImageBytes = 512LL * 1024LL * 1024LL;

    static PinWindowManager& instance();

    explicit PinWindowManager(QObject* parent = nullptr);
    ~PinWindowManager() override;

    void setDefaultConfigStore(janus::base::IConfigStore* config) noexcept { m_defaultConfig = config; }
    janus::base::IConfigStore* defaultConfigStore() const noexcept { return m_defaultConfig; }

    // Creates and shows a PinWindow. Returns nullptr if rawBaseImage is null.
    PinWindow* pinImage(const QImage& rawBaseImage,
                        const VectorAnnotationDoc& annotations = {},
                        const QPoint& globalContentTopLeft = QPoint(INT_MIN, INT_MIN),
                        janus::base::IConfigStore* configOverride = nullptr);

    // Reads RGBA PNG / QImage / local image file URI from system clipboard and creates a PinWindow.
    // Returns nullptr cleanly when clipboard contains no valid image.
    PinWindow* pinFromClipboard(janus::base::IConfigStore* configOverride = nullptr);

    // Creates a PinWindow from a Screenshots Library record (restoring editable vector layers).
    PinWindow* pinLibraryRecord(const janus::core::ScreenshotRecord& record,
                                const QString& databasePath = {},
                                const QString& libraryRootDir = {},
                                janus::base::IConfigStore* configOverride = nullptr);

    QList<PinWindow*> activePins() const;
    int               pinCount() const noexcept;
    int               clickThroughPinCount() const noexcept;
    qint64            totalPinnedImageBytes() const noexcept;

    // Disables click-through on all active PinWindows and returns the number unlocked.
    int  unlockAllClickThrough();
    void closeAllPins();

signals:
    void pinCreated(janus::uikit::PinWindow* pin);
    void pinClosed(janus::uikit::PinWindow* pin);
    void pinCountChanged(int activeCount);
    void openInViewerRequested(const QString& archivedOrigPath, const QImage& compositedImage);
    void locateInLibraryRequested(qint64 recordId, const QString& archivedOrigPath);

private:
    void registerPin(PinWindow* pin);
    void pruneDeadPins();
    void enforceCapacityForIncoming(qint64 incomingBytes);

    QList<QPointer<PinWindow>> m_pins;
    janus::base::IConfigStore* m_defaultConfig = nullptr;
    bool                       m_aboutToQuitConnected = false;
};

}  // namespace janus::uikit
