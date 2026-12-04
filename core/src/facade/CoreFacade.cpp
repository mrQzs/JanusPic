#include "janus/facade/CoreFacade.h"

#include "DocumentSession.h"
#include "janus/core/CoreContext.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/EditorSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImagePyramid.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IEditOperationBase.h"
#include "janus/plugin/PluginParamSchema.h"
#include "janus/plugin/ServiceLocator.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRect>
#include <QSize>
#include <QString>
#include <QThread>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace janus::facade {
namespace {

QString toQString(std::string_view s) {
    return QString::fromUtf8(s.data(), qsizetype(s.size()));
}

std::string toStdString(const QString& s) {
    const QByteArray utf8 = s.toUtf8();
    return std::string(utf8.constData(), size_t(utf8.size()));
}

class EditOperationBaseRegistryImpl final : public janus::plugin::IEditOperationBaseRegistry {
public:
    bool registerOperationBase(janus::plugin::IEditOperationBase* operation) override {
        if (!operation) return false;
        const QString opId = operation->id().trimmed();
        if (opId.isEmpty()) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_ops.insert(opId, operation);
        return true;
    }

    void unregisterOperationBase(const QString& id) override {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_ops.remove(id.trimmed());
    }

    janus::plugin::IEditOperationBase* operationBase(const QString& id) const override {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_ops.value(id.trimmed(), nullptr);
    }

    std::vector<std::string> operationIds() const override {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<std::string> ids;
        ids.reserve(size_t(m_ops.size()));
        for (auto it = m_ops.constBegin(); it != m_ops.constEnd(); ++it) {
            ids.push_back(toStdString(it.key()));
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

private:
    mutable std::mutex m_mutex;
    QHash<QString, janus::plugin::IEditOperationBase*> m_ops;
};

}  // namespace

class CoreFacade::Impl final : public ITileSurfaceProvider {
public:
    Impl(janus::base::ILogger* logger, janus::base::IConfigStore* config)
        : context(logger, config) {
        context.registerBuiltinImageSources();
        context.services()->registerService<janus::plugin::IEditOperationBaseRegistry>(&opRegistry);
        displayProfile = janus::core::detectMonitorProfile(QString());

        const auto forwardTopic = [this](const char* topic) {
            const QString qTopic = QString::fromLatin1(topic);
            auto id = context.eventBus()->subscribe(qTopic, [this, topicStr = std::string(topic)](const QVariantMap& payload) {
                handleInternalEvent(topicStr, payload);
                emitExternalEvent(topicStr, payload);
            });
            internalSubIds.push_back(id);
        };
        forwardTopic(janus::core::topics::kDocumentLoading);
        forwardTopic(janus::core::topics::kDocumentOpened);
        forwardTopic(janus::core::topics::kDocumentClosed);
        forwardTopic(janus::core::topics::kDocumentError);
        forwardTopic(janus::core::topics::kDirectoryChanged);
        forwardTopic(janus::core::topics::kDirectoryScanCompleted);
        forwardTopic(janus::core::topics::kTaskProgress);
    }

    ~Impl() override {
        for (const auto id : internalSubIds) {
            context.eventBus()->unsubscribe(id);
        }
        context.services()->unregisterService<janus::plugin::IEditOperationBaseRegistry>();
    }

    uint64_t currentStateRevision() const {
        return uint64_t(context.document()->stateRevision()) + editRevisionBump;
    }

    void syncEditorFromDocument() {
        auto* doc = context.document();
        if (!doc || !doc->isOpen()) {
            editor.closed(doc ? doc->stateRevision() : 1);
            return;
        }
        const QImage img = doc->currentImage();
        if (img.isNull()) {
            editor.closed(doc->stateRevision());
            return;
        }
        const quint64 docRev = doc->stateRevision();
        if (editor.state() != janus::core::EditorSession::State::Ready
            || editor.version().document != docRev) {
            editor.opened(doc->currentPath(), doc->currentPage(), img,
                          !doc->currentIsDownscaled(), docRev);
        }
    }

    void waitForSessionIdle(int timeoutMs = 5000) {
        auto* docSession = dynamic_cast<janus::core::DocumentSession*>(context.document());
        if (!docSession) return;
        if (QCoreApplication::instance() && QThread::currentThread() == docSession->thread()) {
            QDeadlineTimer deadline(timeoutMs);
            while (!docSession->idleForDiagnostics() && !deadline.hasExpired()) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
    }

    void handleInternalEvent(const std::string& topic, const QVariantMap& payload) {
        if (topic == janus::core::topics::kDocumentOpened) {
            lastDocumentError = false;
            syncEditorFromDocument();
        } else if (topic == janus::core::topics::kDocumentClosed) {
            editor.closed(context.document()->stateRevision());
        } else if (topic == janus::core::topics::kDocumentError) {
            lastDocumentError = true;
            const bool pageChange = payload.contains(QStringLiteral("page"));
            editor.failed(context.document()->stateRevision(), pageChange);
        }
    }

    void emitExternalEvent(std::string_view topic, const QVariantMap& payload) {
        const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(payload))
                                    .toJson(QJsonDocument::Compact);
        const std::string jsonStr(json.constData(), size_t(json.size()));
        std::vector<EventCallback> callbacks;
        {
            std::lock_guard<std::mutex> lock(eventMutex);
            callbacks.reserve(eventSubscribers.size());
            for (const auto& entry : eventSubscribers) {
                if (entry.cb) callbacks.push_back(entry.cb);
            }
        }
        for (const auto& cb : callbacks) {
            cb(topic, jsonStr);
        }
    }

    bool acquireTile(const TileRequest& req, janus::spi::PixelBuffer& outRgba8) override {
        outRgba8 = {};
        if (req.tileSize == 0 || req.tileSize > 512 || req.level < 0
            || req.tileX < 0 || req.tileY < 0) {
            return false;
        }
        auto* doc = context.document();
        if (!doc || !doc->isOpen()) return false;

        const uint64_t rev = currentStateRevision();
        if (req.generation != 0 && req.generation != rev) {
            return false;
        }

        std::shared_ptr<const janus::core::IImagePyramid> pyramid;
        if (editor.state() == janus::core::EditorSession::State::Ready && editor.isModified()) {
            const auto snap = editor.snapshot(doc->stateRevision());
            if (!snap.image.isNull()) {
                pyramid = janus::core::makeMemoryPyramid(snap.image);
            }
        }
        if (!pyramid) {
            if (auto* pyrDoc = dynamic_cast<const janus::core::IPyramidDocumentSession*>(doc)) {
                pyramid = pyrDoc->currentPyramid();
            }
            if (!pyramid) {
                const QImage img = doc->currentImage();
                if (!img.isNull()) {
                    pyramid = janus::core::makeMemoryPyramid(img);
                }
            }
        }
        if (!pyramid) return false;

        const QList<QSize> levels = pyramid->levelSizes();
        if (req.level >= levels.size()) return false;
        const QSize levelSize = levels.at(req.level);
        if (!levelSize.isValid() || levelSize.isEmpty()) return false;

        const qint64 x0 = qint64(req.tileX) * qint64(req.tileSize);
        const qint64 y0 = qint64(req.tileY) * qint64(req.tileSize);
        if (x0 >= levelSize.width() || y0 >= levelSize.height()) {
            return false;
        }
        const int rw = int(std::min<qint64>(req.tileSize, levelSize.width() - x0));
        const int rh = int(std::min<qint64>(req.tileSize, levelSize.height() - y0));
        if (rw <= 0 || rh <= 0) return false;

        const QImage rawTile = pyramid->readRegion(req.level, QRect(int(x0), int(y0), rw, rh), nullptr);
        if (rawTile.isNull()) return false;

        QImage displayTile = janus::core::convertImageForDisplay(rawTile, displayProfile, displaySettings);
        if (displayTile.isNull()) return false;
        if (displayTile.format() != QImage::Format_RGBA8888) {
            displayTile = displayTile.convertToFormat(QImage::Format_RGBA8888);
        }
        if (displayTile.isNull()) return false;

        outRgba8.width = uint32_t(displayTile.width());
        outRgba8.height = uint32_t(displayTile.height());
        outRgba8.strideBytes = uint32_t(displayTile.width()) * 4u;
        outRgba8.format = janus::spi::PixelFormat::Rgba8888;
        outRgba8.bytes.resize(size_t(outRgba8.strideBytes) * size_t(outRgba8.height));
        for (uint32_t y = 0; y < outRgba8.height; ++y) {
            std::memcpy(outRgba8.bytes.data() + size_t(y) * outRgba8.strideBytes,
                        displayTile.constScanLine(int(y)),
                        outRgba8.strideBytes);
        }
        return true;
    }

    void setViewportHint(uint32_t widthPx, uint32_t heightPx, double zoom, double dpr) override {
        const double scale = (std::isfinite(dpr) && dpr > 0.0) ? dpr : 1.0;
        const double z = (std::isfinite(zoom) && zoom > 0.0) ? zoom : 1.0;
        const int physW = std::max(0, int(std::lround(double(widthPx) * scale * z)));
        const int physH = std::max(0, int(std::lround(double(heightPx) * scale * z)));
        context.document()->setViewportHint(QSize(physW, physH));
    }

    struct EventSubscriber {
        uint64_t      id = 0;
        EventCallback cb;
    };

    janus::core::CoreContext            context;
    EditOperationBaseRegistryImpl       opRegistry;
    janus::core::EditorSession          editor;
    janus::core::DisplayProfileInfo     displayProfile;
    janus::core::DisplayColorSettings   displaySettings;
    uint64_t                            editRevisionBump = 0;
    bool                                lastDocumentError = false;
    std::vector<janus::plugin::IEventBus::SubscriptionId> internalSubIds;
    std::mutex                          eventMutex;
    uint64_t                            nextSubscriberId = 1;
    std::vector<EventSubscriber>        eventSubscribers;
};

CoreFacade::CoreFacade(janus::base::ILogger* logger, janus::base::IConfigStore* config)
    : m_impl(std::make_unique<Impl>(logger, config)) {}

CoreFacade::~CoreFacade() = default;

bool CoreFacade::openImage(std::string_view pathUtf8) {
    if (pathUtf8.empty()) return false;
    m_impl->lastDocumentError = false;
    const QString qPath = toQString(pathUtf8);
    if (!m_impl->context.document()->open(qPath)) {
        return false;
    }
    m_impl->waitForSessionIdle();
    m_impl->syncEditorFromDocument();
    auto* doc = m_impl->context.document();
    const bool ok = !m_impl->lastDocumentError
        && doc->isOpen()
        && !doc->currentImage().isNull()
        && m_impl->editor.state() == janus::core::EditorSession::State::Ready
        && m_impl->editor.version().document == doc->stateRevision();
    if (!ok) {
        closeDocument();
    }
    return ok;
}

void CoreFacade::closeDocument() {
    m_impl->context.document()->close();
    m_impl->editor.closed(m_impl->context.document()->stateRevision());
}

bool CoreFacade::setCurrentPage(int32_t page) {
    auto* doc = m_impl->context.document();
    if (!doc || !doc->isOpen()) return false;
    if (page < 0 || page >= doc->pageCount()) return false;
    m_impl->lastDocumentError = false;
    doc->setCurrentPage(page);
    m_impl->waitForSessionIdle();
    m_impl->syncEditorFromDocument();
    return !m_impl->lastDocumentError && doc->currentPage() == page;
}

bool CoreFacade::navigateSeed(std::string_view seedPathUtf8) {
    return m_impl->context.navigator()->setCurrent(toQString(seedPathUtf8));
}

std::string CoreFacade::navigateNext() {
    return toStdString(m_impl->context.navigator()->next());
}

std::string CoreFacade::navigatePrevious() {
    return toStdString(m_impl->context.navigator()->previous());
}

DocumentStateSnapshot CoreFacade::state() const {
    DocumentStateSnapshot snap;
    auto* doc = m_impl->context.document();
    snap.isOpen = doc->isOpen();
    snap.path = toStdString(doc->currentPath());
    snap.currentPage = doc->currentPage();
    snap.pageCount = doc->pageCount();
    snap.isDownscaled = doc->currentIsDownscaled();
    snap.stateRevision = m_impl->currentStateRevision();

    QImage img;
    if (m_impl->editor.state() == janus::core::EditorSession::State::Ready) {
        const auto edSnap = m_impl->editor.snapshot(doc->stateRevision());
        img = edSnap.image;
        snap.canUndo = m_impl->editor.canUndo();
        snap.canRedo = m_impl->editor.canRedo();
        snap.isModified = m_impl->editor.isModified();
        snap.editorRevision = m_impl->editor.version().revision;
    } else {
        img = doc->currentImage();
    }

    if (!img.isNull()) {
        snap.width = uint32_t(img.width());
        snap.height = uint32_t(img.height());
        const auto hdr = janus::core::inspectHdrImage(img);
        snap.isHdr = hdr.isHdr();
        snap.colorBadgeText = toStdString(
            janus::core::formatDisplayColorBadge(hdr, m_impl->displayProfile, m_impl->displaySettings));
    }
    return snap;
}

ITileSurfaceProvider* CoreFacade::tileProvider() noexcept {
    return m_impl.get();
}

void CoreFacade::setDisplayProfile(std::string_view screenId, bool iccEnabled, bool hdrToneMap) {
    setDisplayProfile(screenId, 0, {}, iccEnabled, hdrToneMap);
}

void CoreFacade::setDisplayProfile(std::string_view screenId,
                                   uint64_t nativeDisplayHandle,
                                   std::string_view platformToken,
                                   bool iccEnabled,
                                   bool hdrToneMap) {
    janus::core::DisplayScreenDescriptor desc;
    desc.screenName = toQString(screenId);
    desc.nativeDisplayHandle = quintptr(nativeDisplayHandle);
    desc.platformToken = QByteArray(platformToken.data(), qsizetype(platformToken.size()));
    m_impl->displayProfile = janus::core::detectMonitorProfile(desc);
    m_impl->displaySettings.iccEnabled = iccEnabled;
    m_impl->displaySettings.hdrToneMapToSdr = hdrToneMap;
}

std::vector<std::string> CoreFacade::listCommandIds() const {
    const auto all = m_impl->context.commands()->all();
    std::vector<std::string> ids;
    ids.reserve(size_t(all.size()));
    for (const auto& cmd : all) {
        ids.push_back(toStdString(cmd.id));
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

bool CoreFacade::triggerCommand(std::string_view commandId) {
    return m_impl->context.commands()->trigger(toQString(commandId));
}

bool CoreFacade::registerEditOperation(janus::plugin::IEditOperationBase* op) {
    return m_impl->opRegistry.registerOperationBase(op);
}

void CoreFacade::unregisterEditOperation(std::string_view toolId) {
    m_impl->opRegistry.unregisterOperationBase(toQString(toolId));
}

std::string CoreFacade::queryToolSchemaJson(std::string_view toolId) const {
    auto* op = m_impl->opRegistry.operationBase(toQString(toolId));
    return op ? op->parameterSchemaJson() : std::string{};
}

bool CoreFacade::applyToolParameters(std::string_view toolId,
                                     std::string_view paramsJson,
                                     uint64_t expectedRevision) {
    if (m_impl->editor.state() != janus::core::EditorSession::State::Ready) {
        return false;
    }
    const uint64_t currentRev = m_impl->currentStateRevision();
    if (expectedRevision != currentRev) {
        return false;
    }

    auto* op = m_impl->opRegistry.operationBase(toQString(toolId));
    if (!op) {
        return false;
    }

    QVariantMap params;
    if (!paramsJson.empty()) {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(
            QByteArray(paramsJson.data(), qsizetype(paramsJson.size())), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            return false;
        }
        const std::string schema = op->parameterSchemaJson();
        if (!schema.empty() && !janus::plugin::validateParamsAgainstSchema(schema, paramsJson)) {
            return false;
        }
        params = doc.object().toVariantMap();
    } else {
        const std::string schema = op->parameterSchemaJson();
        if (!schema.empty() && !janus::plugin::validateParamsAgainstSchema(schema, "{}")) {
            return false;
        }
    }

    const quint64 docRev = m_impl->context.document()->stateRevision();
    const auto snap = m_impl->editor.snapshot(docRev);
    if (!snap.isValid()) {
        return false;
    }

    const QImage output = op->apply(snap.image, params, nullptr);
    if (output.isNull()) {
        return false;
    }
    if (!m_impl->editor.tryApply(output, snap.version, docRev)) {
        return false;
    }
    ++m_impl->editRevisionBump;
    return true;
}

bool CoreFacade::undo() {
    if (!m_impl->editor.canUndo()) return false;
    const QImage img = m_impl->editor.undo(m_impl->context.document()->stateRevision());
    if (img.isNull()) return false;
    ++m_impl->editRevisionBump;
    return true;
}

bool CoreFacade::redo() {
    if (!m_impl->editor.canRedo()) return false;
    const QImage img = m_impl->editor.redo(m_impl->context.document()->stateRevision());
    if (img.isNull()) return false;
    ++m_impl->editRevisionBump;
    return true;
}

uint64_t CoreFacade::subscribeEvents(EventCallback cb) {
    if (!cb) return 0;
    std::lock_guard<std::mutex> lock(m_impl->eventMutex);
    const uint64_t id = m_impl->nextSubscriberId++;
    m_impl->eventSubscribers.push_back({id, std::move(cb)});
    return id;
}

void CoreFacade::unsubscribeEvents(uint64_t subscriptionId) {
    std::lock_guard<std::mutex> lock(m_impl->eventMutex);
    m_impl->eventSubscribers.erase(
        std::remove_if(m_impl->eventSubscribers.begin(), m_impl->eventSubscribers.end(),
                       [subscriptionId](const Impl::EventSubscriber& e) {
                           return e.id == subscriptionId;
                       }),
        m_impl->eventSubscribers.end());
}

janus::core::ICoreContext* CoreFacade::rawContext() const noexcept {
    return &m_impl->context;
}

}  // namespace janus::facade
