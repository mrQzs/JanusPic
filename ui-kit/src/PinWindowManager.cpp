#include "janus/uikit/PinWindowManager.h"

#include "janus/core/JxlLosslessCodec.h"
#include "janus/uikit/PngClipboardExporter.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QScreen>
#include <QUrl>

#include <algorithm>

namespace janus::uikit {

PinWindowManager& PinWindowManager::instance() {
    static PinWindowManager s_manager;
    return s_manager;
}

PinWindowManager::PinWindowManager(QObject* parent) : QObject(parent) {}

PinWindowManager::~PinWindowManager() {
    if (QCoreApplication::instance() && !QCoreApplication::closingDown()) {
        closeAllPins();
    } else {
        m_pins.clear();
    }
}

void PinWindowManager::pruneDeadPins() {
    m_pins.erase(std::remove_if(m_pins.begin(), m_pins.end(),
                                [](const QPointer<PinWindow>& p) { return p.isNull(); }),
                 m_pins.end());
}

PinWindow* PinWindowManager::pinImage(const QImage& rawBaseImage,
                                      const VectorAnnotationDoc& annotations,
                                      const QPoint& globalContentTopLeft,
                                      janus::base::IConfigStore* configOverride) {
    if (rawBaseImage.isNull() || rawBaseImage.width() <= 0 || rawBaseImage.height() <= 0)
        return nullptr;

    pruneDeadPins();
    const qint64 incomingBytes = static_cast<qint64>(rawBaseImage.sizeInBytes()) * 2LL;
    enforceCapacityForIncoming(incomingBytes);
    janus::base::IConfigStore* cfg = configOverride ? configOverride : m_defaultConfig;
    auto* pin = new PinWindow(rawBaseImage, annotations, cfg, nullptr);

    if (globalContentTopLeft.x() != INT_MIN && globalContentTopLeft.y() != INT_MIN) {
        pin->moveContentTopLeftToGlobal(globalContentTopLeft);
    } else {
        QScreen* scr = QGuiApplication::screenAt(QCursor::pos());
        if (!scr)
            scr = QGuiApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

        // Auto-fit initial scale if image exceeds 75% of screen dimensions.
        const QRect cr = pin->contentRect();
        const qreal maxW = avail.width() * 0.75;
        const qreal maxH = avail.height() * 0.75;
        if (cr.width() > maxW || cr.height() > maxH) {
            const qreal fitScale = std::min(maxW / std::max(1, cr.width()),
                                            maxH / std::max(1, cr.height()));
            pin->setZoomScale(fitScale);
        }

        const int cascade = (int(m_pins.size()) % 6) * 22;
        const QPoint centered(avail.center().x() - pin->width() / 2 + cascade,
                              avail.center().y() - pin->height() / 2 + cascade);
        pin->move(centered);
    }

    registerPin(pin);
    pin->show();
    pin->raise();

    emit pinCreated(pin);
    emit pinCountChanged(pinCount());
    return pin;
}

PinWindow* PinWindowManager::pinFromClipboard(janus::base::IConfigStore* configOverride) {
    QClipboard* clip = QGuiApplication::clipboard();
    if (!clip)
        return nullptr;
    const QMimeData* mime = clip->mimeData();
    if (!mime)
        return nullptr;

    QImage img;
    QByteArray pngBytes = mime->data(QStringLiteral("image/png"));
    if (pngBytes.isEmpty())
        pngBytes = mime->data(QStringLiteral("PNG"));
    if (!pngBytes.isEmpty()) {
        janus::core::JxlLosslessCodec::decodePngToRgba(pngBytes, img);
        if (!img.isNull() && mime->hasImage()) {
            const QImage clipImg = clip->image();
            if (clipImg.size() == img.size()
                && std::isfinite(clipImg.devicePixelRatio())
                && clipImg.devicePixelRatio() > 0.0) {
                img.setDevicePixelRatio(clipImg.devicePixelRatio());
            }
        }
    }

    if (img.isNull() && mime->hasImage()) {
        img = clip->image();
    }

    if (img.isNull() && mime->hasUrls()) {
        for (const QUrl& url : mime->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString localPath = url.toLocalFile();
            if (!QFileInfo::exists(localPath))
                continue;
            img = PngClipboardExporter::loadCompositedRgba(localPath);
            if (!img.isNull())
                break;
        }
    }

    if (img.isNull())
        return nullptr;

    return pinImage(img, {}, QPoint(INT_MIN, INT_MIN), configOverride);
}

PinWindow* PinWindowManager::pinLibraryRecord(const janus::core::ScreenshotRecord& record,
                                              const QString& databasePath,
                                              const QString& libraryRootDir,
                                              janus::base::IConfigStore* configOverride) {
    if (record.origPath.trimmed().isEmpty())
        return nullptr;

    const QImage rawBase = PngClipboardExporter::loadCompositedRgba(record.origPath, QString{});
    if (rawBase.isNull())
        return nullptr;

    VectorAnnotationDoc doc;
    if (!record.annotationJson.trimmed().isEmpty())
        doc.fromJson(record.annotationJson);

    PinWindow* pin = pinImage(rawBase, doc, QPoint(INT_MIN, INT_MIN), configOverride);
    if (!pin)
        return nullptr;

    pin->setLibraryBinding(record.id, record.origPath, databasePath, libraryRootDir);
    return pin;
}

void PinWindowManager::registerPin(PinWindow* pin) {
    if (!m_aboutToQuitConnected) {
        if (auto* app = QCoreApplication::instance()) {
            m_aboutToQuitConnected = true;
            connect(app, &QCoreApplication::aboutToQuit,
                    this, &PinWindowManager::closeAllPins);
        }
    }
    m_pins.push_back(QPointer<PinWindow>(pin));

    connect(pin, &PinWindow::openInViewerRequested,
            this, &PinWindowManager::openInViewerRequested);
    connect(pin, &PinWindow::locateInLibraryRequested,
            this, &PinWindowManager::locateInLibraryRequested);

    connect(pin, &PinWindow::pinClosing, this, [this](PinWindow* closing) {
        m_pins.removeAll(QPointer<PinWindow>(closing));
        pruneDeadPins();
        emit pinClosed(closing);
        emit pinCountChanged(pinCount());
    });
    connect(pin, &QObject::destroyed, this, [this](QObject*) {
        const int before = int(m_pins.size());
        pruneDeadPins();
        if (int(m_pins.size()) != before)
            emit pinCountChanged(pinCount());
    });
}

QList<PinWindow*> PinWindowManager::activePins() const {
    QList<PinWindow*> out;
    out.reserve(m_pins.size());
    for (const QPointer<PinWindow>& p : m_pins) {
        if (!p.isNull())
            out.push_back(p.data());
    }
    return out;
}

int PinWindowManager::pinCount() const noexcept {
    int n = 0;
    for (const QPointer<PinWindow>& p : m_pins) {
        if (!p.isNull())
            ++n;
    }
    return n;
}

int PinWindowManager::clickThroughPinCount() const noexcept {
    int n = 0;
    for (const QPointer<PinWindow>& p : m_pins) {
        if (!p.isNull() && p->isClickThrough())
            ++n;
    }
    return n;
}

qint64 PinWindowManager::totalPinnedImageBytes() const noexcept {
    qint64 total = 0;
    for (const QPointer<PinWindow>& p : m_pins) {
        if (!p.isNull()) {
            // Account for clean raw base + display/composited backing buffer.
            total += static_cast<qint64>(p->rawBaseImage().sizeInBytes()) * 2LL;
        }
    }
    return total;
}

void PinWindowManager::enforceCapacityForIncoming(qint64 incomingBytes) {
    pruneDeadPins();
    while (!m_pins.isEmpty()
           && (pinCount() >= kMaxActivePins
               || (pinCount() >= 1 && totalPinnedImageBytes() + std::max<qint64>(0, incomingBytes) > kMaxPinImageBytes))) {
        PinWindow* victim = nullptr;
        int victimIdx = -1;
        for (int i = 0; i < m_pins.size(); ++i) {
            if (!m_pins[i].isNull()) {
                victim = m_pins[i].data();
                victimIdx = i;
                break;
            }
        }
        if (!victim || victimIdx < 0)
            break;
        m_pins.removeAt(victimIdx);
        if (victim->libraryRecordId() > 0) {
            (void)victim->persistAnnotationsToLibrary();
        }
        victim->disconnect(this);
        victim->setAttribute(Qt::WA_DeleteOnClose, false);
        victim->close();
        emit pinClosed(victim);
        delete victim;
        pruneDeadPins();
    }
}

int PinWindowManager::unlockAllClickThrough() {
    pruneDeadPins();
    int unlocked = 0;
    for (const QPointer<PinWindow>& p : m_pins) {
        if (!p.isNull() && p->isClickThrough()) {
            p->setClickThrough(false);
            ++unlocked;
        }
    }
    return unlocked;
}

void PinWindowManager::closeAllPins() {
    const QList<QPointer<PinWindow>> snapshot = m_pins;
    m_pins.clear();
    for (const QPointer<PinWindow>& guard : snapshot) {
        if (PinWindow* pin = guard.data()) {
            pin->disconnect(this);
            pin->setAttribute(Qt::WA_DeleteOnClose, false);
            pin->close();
            emit pinClosed(pin);
            delete pin;
        }
    }
    emit pinCountChanged(0);
}

}  // namespace janus::uikit
