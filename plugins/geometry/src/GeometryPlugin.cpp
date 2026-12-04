#include <QCoreApplication>
#include "GeometryEngine.h"
#include "CropRotateDialog.h"
#include "CropRotateOperation.h"
#include "janus/base/FutureResult.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QInputDialog>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <functional>
#include <utility>
#include "TurboJpegTransform.h"
namespace {

// B6-09:把一键命令的结果交给主窗口画布顶部的反馈条(没有该入口时静默)。
void editFeedback(janus::core::ICoreContext* ctx, const char* kind, const QString& title,
                  const QString& detail = {}, const QString& commandId = {}) {
    if (!ctx || !ctx->services()) return;
    if (auto* host = ctx->services()->get<janus::uikit::IHostUiService>())
        host->showEditFeedback(QString::fromLatin1(kind), title, detail, commandId);
}

// Cross-platform jpegtran lookup (application dir, plugin dir, PATH, or
// CMake-configured JANUS_JPEGTRAN_EXECUTABLE). Forward-declared here so
// line numbers below match lupdate; defined at the bottom of the file.
QString jpegtranPath(); struct LosslessResult; LosslessResult rotateJpegLosslessDispatch(const QString& tool, const QString& path, int degrees);

struct LosslessResult {
    bool ok = false;
    QString error;
};

LosslessResult rotateJpegFile(const QString& tool, const QString& path,
                              int degrees) {
    const QFileInfo sourceInfo(path);
    QTemporaryFile tmp(sourceInfo.absolutePath() + QStringLiteral("/.") +
                       sourceInfo.fileName() + QStringLiteral(".janus-jt-XXXXXX"));
    if (!tmp.open()) return {false, qtTrId("无法创建临时文件")};
    const QString tmpOut = tmp.fileName();
    tmp.close();

    QProcess proc;
    proc.start(tool,
               {QStringLiteral("-rotate"), QString::number(degrees),
                QStringLiteral("-trim"), QStringLiteral("-copy"), QStringLiteral("all"),
                QStringLiteral("-optimize"),
                QStringLiteral("-outfile"), QDir::toNativeSeparators(tmpOut),
                QDir::toNativeSeparators(path)});
    const bool processOk = proc.waitForFinished(15000) &&
                           proc.exitStatus() == QProcess::NormalExit &&
                           proc.exitCode() == 0;
    if (!processOk) {
        const QString detail =
            QString::fromLocal8Bit(proc.readAllStandardError().left(4096));
        return {false, detail.isEmpty() ? proc.errorString() : detail};
    }

    QFile in(tmpOut);
    if (!in.open(QIODevice::ReadOnly))
        return {false, qtTrId("无法读取 jpegtran 输出")};
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return {false, out.errorString()};
    QByteArray chunk(1024 * 1024, Qt::Uninitialized);
    for (;;) {
        const qint64 got = in.read(chunk.data(), chunk.size());
        if (got < 0) {
            out.cancelWriting();
            return {false, in.errorString()};
        }
        if (got == 0) break;
        if (out.write(chunk.constData(), got) != got) {
            out.cancelWriting();
            return {false, out.errorString()};
        }
    }
    if (!out.commit()) return {false, out.errorString()};
    return {true, {}};
}

class GeometryPlugin final : public janus::plugin::IPlugin {
public:
    ~GeometryPlugin() override { stopAsync(); }

    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.geometry");
        m.name      = QStringLiteral("Geometry Transform");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("edit");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        m_edit = m_ctx->services()->get<janus::uikit::IImageEditUiService>();
        if (!m_edit) return false;
        m_pool.setMaxThreadCount(1);
        // B7-T4:裁剪 / 旋转 / 拉直 / 翻转记成可重调的一步。
        m_registry = m_ctx->services()->get<janus::uikit::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_cropRotateOp)) m_registry = nullptr;

        // 快捷键留 Ctrl+Alt 区避免与内核显示级旋转冲突；用户可经 P08 重绑。
        const auto frame = [](int rot90, bool flipH, bool flipV) {
            auto s = geometry::CropRotateOperation::fullFrame();
            s.rot90 = rot90;
            s.flipH = flipH;
            s.flipV = flipV;
            return s;
        };
        registerTransform(QStringLiteral("com.janus.geometry.rotate90"),
                          qtTrId("顺时针旋转 90°"), QStringLiteral("Ctrl+Alt+Right"), frame(90, false, false));
        registerTransform(QStringLiteral("com.janus.geometry.rotate270"),
                          qtTrId("逆时针旋转 90°"), QStringLiteral("Ctrl+Alt+Left"), frame(270, false, false));
        registerTransform(QStringLiteral("com.janus.geometry.rotate180"),
                          qtTrId("旋转 180°"), QString(), frame(180, false, false));
        registerTransform(QStringLiteral("com.janus.geometry.flip-h"),
                          qtTrId("水平翻转"), QStringLiteral("Ctrl+Alt+H"), frame(0, true, false));
        registerTransform(QStringLiteral("com.janus.geometry.flip-v"),
                          qtTrId("垂直翻转"), QStringLiteral("Ctrl+Alt+V"), frame(0, false, true));

        // 交互式裁剪：自由 / 1:1 / 4:3 / 16:9（圈选 Rubber Band，比例锁定）。
        registerCrop(QStringLiteral("com.janus.geometry.crop-free"),
                     qtTrId("裁剪（自由）..."), 0.0);
        registerCrop(QStringLiteral("com.janus.geometry.crop-1-1"),
                     qtTrId("裁剪 1:1..."), 1.0);
        registerCrop(QStringLiteral("com.janus.geometry.crop-4-3"),
                     qtTrId("裁剪 4:3..."), 4.0 / 3.0);
        registerCrop(QStringLiteral("com.janus.geometry.crop-16-9"),
                     qtTrId("裁剪 16:9..."), 16.0 / 9.0);

        // 裁剪/旋转工作台：可视化裁剪框 + 比例预设 + 校正角 + 旋转翻转，一次合成应用。
        {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.geometry.crop-rotate");
            cmd.title   = qtTrId("裁剪 / 旋转工作台...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onCropRotateWorkbench(); };
            m_ctx->commands()->registerCommand(cmd);
            m_commandIds << cmd.id;
        }

        if (geometry::arbitraryRotationSupported()) {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.geometry.rotate-arbitrary");
            cmd.title   = qtTrId("任意角度旋转...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onRotateArbitrary(); };
            m_ctx->commands()->registerCommand(cmd);
            m_commandIds << cmd.id;
        }

        registerSimple(QStringLiteral("com.janus.geometry.undo"),
                       qtTrId("撤销编辑"), QStringLiteral("Ctrl+Alt+Z"),
                       [this]() { if (m_edit) m_edit->undo(); });
        registerSimple(QStringLiteral("com.janus.geometry.redo"),
                       qtTrId("重做编辑"), QStringLiteral("Ctrl+Alt+Y"),
                       [this]() { if (m_edit) m_edit->redo(); });

        // P11 切片 4：无损 JPEG 旋转（jpegtran，文件级，免重编码）。
        // 工具不存在的构建不注册命令。
        if (janus::geometry::hasTurboJpegSupport() || !jpegtranPath().isEmpty()) {
            registerSimple(QStringLiteral("com.janus.geometry.lossless-90"),
                           qtTrId("无损旋转 JPEG 90°（文件）"), QString(),
                           [this]() { onLosslessRotate(90); });
            registerSimple(QStringLiteral("com.janus.geometry.lossless-270"),
                           qtTrId("无损旋转 JPEG -90°（文件）"), QString(),
                           [this]() { onLosslessRotate(270); });
            registerSimple(QStringLiteral("com.janus.geometry.lossless-180"),
                           qtTrId("无损旋转 JPEG 180°（文件）"), QString(),
                           [this]() { onLosslessRotate(180); });
        }

        // Pixel history and stale-result validation belong to EditorSession.
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands()) {
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        }
        m_commandIds.clear();
        stopAsync();
        if (m_registry) m_registry->unregisterOperation(m_cropRotateOp.id());
        m_registry = nullptr;
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void registerTransform(const QString& id, const QString& title, const QString& shortcut,
                           geometry::CropRotateModel::Snapshot state) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, title, state]() { applyGeometry(title, state, {}, {}, /*announce=*/true); };
        m_ctx->commands()->registerCommand(cmd);
        m_commandIds << id;
    }

    void registerCrop(const QString& id, const QString& title, double aspect) {
        janus::plugin::Command cmd;
        cmd.id      = id;
        cmd.title   = title;
        cmd.anchor  = QStringLiteral("main_menu/plugins");
        cmd.trigger = [this, aspect, title]() {
            if (!m_edit) return;
            m_edit->setRegionSelectionHint(title, qtTrId("拖出选框，松开即裁剪"),
                                           QStringLiteral("crop"), 0);
            m_edit->beginRegionSelection(aspect, [this](const QRect& rect) {
                if (!rect.isValid()) return;   // Esc 取消
                const auto snapshot = m_edit->captureSnapshot();
                const QSize size = snapshot.image.size();
                if (size.isEmpty()) return;
                auto state = geometry::CropRotateOperation::fullFrame();
                state.box = QRectF(double(rect.x()) / size.width(), double(rect.y()) / size.height(),
                                   double(rect.width()) / size.width(), double(rect.height()) / size.height());
                applyGeometry(qtTrId("裁剪"), state, {}, snapshot);
            });
        };
        m_ctx->commands()->registerCommand(cmd);
        m_commandIds << id;
    }

    void registerSimple(const QString& id, const QString& title, const QString& shortcut,
                        std::function<void()> fn) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = std::move(fn);
        m_ctx->commands()->registerCommand(cmd);
        m_commandIds << id;
    }

    // B7-T4:几何操作一律经 CropRotateOperation 算图并记成参数步骤,重开后重算结果逐位一致。
    void applyGeometry(const QString& title, const geometry::CropRotateModel::Snapshot& state,
                       std::function<void()> afterApply = {},
                       janus::core::EditorSnapshot snapshot = {}, bool announce = false) {
        if (!m_edit) return;
        if (!snapshot.isValid()) snapshot = m_edit->captureSnapshot();
        if (snapshot.image.isNull()) return;
        const QVariantMap params = geometry::CropRotateOperation::toParams(state, snapshot.image.size());
        const geometry::CropRotateOperation* op = &m_cropRotateOp;
        applyTransform(title, [op, params](const QImage& img) { return op->apply(img, params, nullptr); },
                       std::move(afterApply), snapshot, announce, params);
    }

    void applyTransform(const QString& title,
                        std::function<QImage(const QImage&)> op,
                        std::function<void()> afterApply = {},
                        janus::core::EditorSnapshot snapshot = {},
                        bool announce = false,
                        QVariantMap params = {}) {
        if (!m_edit || !m_ctx || m_transformWatcher || m_losslessWatcher) return;
        auto* doc = m_ctx->document();
        if (!doc || !doc->isOpen()) return;
        if (!snapshot.isValid()) snapshot = m_edit->captureSnapshot();
        if (!m_edit->isCurrent(snapshot.version)) return;
        const QImage before = snapshot.image;
        if (before.isNull()) return;
        const auto version = snapshot.version;
        const quint64 generation = ++m_jobGeneration;

        auto* watcher = new QFutureWatcher<QImage>();
        m_transformWatcher = watcher;
        QObject::connect(
            watcher, &QFutureWatcher<QImage>::finished, watcher,
            [this, watcher, version, generation, title, announce, beforeSize = before.size(),
             afterApply = std::move(afterApply), params]() mutable {
                auto future = watcher->future();
                auto outcome = janus::base::takeFutureResult(
                    future, m_ctx ? m_ctx->logger() : nullptr,
                    "janus.plugin.geometry", title);
                if (m_transformWatcher == watcher) m_transformWatcher = nullptr;
                watcher->deleteLater();
                if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Canceled
                    || generation != m_jobGeneration || !m_ctx || !m_edit) {
                    return;
                }
                if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Failed
                    || !outcome.value || outcome.value->isNull()) {
                    if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Ok) {
                        const QString msg = QStringLiteral("%1 produced null image").arg(title);
                        if (m_ctx->logger()) m_ctx->logger()->warn(QStringLiteral("janus.plugin.geometry"), msg);
                        else qWarning("janus.plugin.geometry: %s", qPrintable(msg));
                    }
                    editFeedback(m_ctx, "error", qtTrId("%1失败").arg(title), outcome.errorDetail);
                    return;
                }
                const QImage after = std::move(*outcome.value);
                const bool applied = params.isEmpty()
                    ? m_edit->applyRaster(after, title, QString(), version)
                    : m_edit->applyOperation(m_cropRotateOp.id(), params, after, version);
                if (!applied) return;
                // B6-09:一键旋转 / 翻转在画布顶部反馈,尺寸变了写出前后尺寸。
                if (announce)
                    editFeedback(m_ctx, "applied", title, after.size() == beforeSize ? QString()
                        : QStringLiteral("%1 × %2 → %3 × %4").arg(beforeSize.width())
                              .arg(beforeSize.height()).arg(after.width()).arg(after.height()));
                if (afterApply) afterApply();
            });
        watcher->setFuture(QtConcurrent::run(
            &m_pool, [before, op = std::move(op)]() mutable {
                janus::base::HeavyWorkPermit permit;
                return op(before);
            }));
    }

    // 无损 JPEG 旋转：jpegtran 输出临时文件 → QSaveFile 原子替换原文件 →
    // 重载文档。-trim 裁掉无法无损变换的边缘残块；-copy all 保留元数据。
    void onLosslessRotate(int degrees) {
        if (m_transformWatcher || m_losslessWatcher) return;
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !doc->isOpen()) {
            qWarning("geometry: lossless 无打开文档");
            return;
        }
        const QString path = doc->currentPath();
        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix != QLatin1String("jpg") && suffix != QLatin1String("jpeg")) {
            qWarning("geometry: lossless 非 JPEG: %s", qPrintable(path));
            return;
        }

        const quint64 revision = doc->stateRevision();
        if (auto* guard = m_ctx->services()->get<janus::uikit::IDocumentChangeUiService>();
            guard && !guard->confirmDocumentChange()) return;
        // Confirmation may save a copy or process queued work. Never close or
        // rewrite a different document after returning from its modal loop.
        if (!doc->isOpen() || doc->currentPath() != path
            || doc->stateRevision() != revision) return;

        doc->close();
        doc->invalidate(path);
        const quint64 closedRevision = doc->stateRevision();
        const quint64 generation = ++m_jobGeneration;
        auto* watcher = new QFutureWatcher<LosslessResult>();
        m_losslessWatcher = watcher;
        QObject::connect(
            watcher, &QFutureWatcher<LosslessResult>::finished, watcher,
            [this, watcher, path, generation, closedRevision] {
                auto future = watcher->future();
                auto outcome = janus::base::takeFutureResult(
                    future, m_ctx ? m_ctx->logger() : nullptr,
                    "janus.plugin.geometry", qtTrId("无损旋转"));
                if (m_losslessWatcher == watcher) m_losslessWatcher = nullptr;
                watcher->deleteLater();
                if (generation != m_jobGeneration || !m_ctx) return;
                LosslessResult result;
                if (outcome.status == janus::base::FutureTakeOutcome<LosslessResult>::Status::Ok
                    && outcome.value) {
                    result = std::move(*outcome.value);
                } else if (outcome.status == janus::base::FutureTakeOutcome<LosslessResult>::Status::Failed) {
                    result.error = outcome.errorDetail.isEmpty()
                        ? qtTrId("无损旋转异常")
                        : outcome.errorDetail;
                }
                auto* currentDoc = m_ctx->document();
                if (!currentDoc || currentDoc->isOpen()
                    || currentDoc->stateRevision() != closedRevision) return;
                if (!result.ok)
                    qWarning("geometry: jpegtran 失败: %s", qPrintable(result.error));
                currentDoc->invalidate(path);
                currentDoc->open(path);   // 失败也恢复原图
            });
        const QString tool = jpegtranPath();
        watcher->setFuture(QtConcurrent::run(&m_pool, [tool, path, degrees] {
            janus::base::HeavyWorkPermit permit;
            return rotateJpegLosslessDispatch(tool, path, degrees);
        }));
    }

    // 打开裁剪/旋转工作台对话框；用户应用后把合成图作为一个撤销单元压栈。
    void onCropRotateWorkbench() {
        if (!m_edit) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage before = snapshot.image;
        if (before.isNull()) return;
        geometry::CropRotateDialog dlg(before, janus::uikit::hostWindowParent(m_ctx));
        m_edit->adoptEditorDialog(&dlg);   // 片2:可见期品红,exec 返回析构自动回青
        if (dlg.exec() != QDialog::Accepted) return;
        const auto state = dlg.model()->snapshot();
        const bool saveAs = dlg.saveAsRequested();
        applyGeometry(
            qtTrId("裁剪/旋转"), state,
            [this, saveAs] {
                // B3「应用并另存为…」:异步图像已应用后再弹另存为。
                janus::uikit::publishSaveAsRequested(m_ctx, m_edit, saveAs);
            }, snapshot);
    }

    void onRotateArbitrary() {
        if (!m_edit) return;
        const auto snapshot = m_edit->captureSnapshot();
        if (!snapshot.isValid()) return;
        bool ok = false;
        const double degrees = QInputDialog::getDouble(
            janus::uikit::hostWindowParent(m_ctx), qtTrId("任意角度旋转"),
            qtTrId("角度（顺时针为正，扩展画布容纳整图）:"),
            0.0, -360.0, 360.0, 1, &ok);
        if (!ok || qFuzzyIsNull(degrees)) return;
        applyTransform(qtTrId("任意角度旋转 %1°").arg(degrees, 0, 'f', 1), [degrees](const QImage& img) {
            return geometry::rotateArbitrary(img, degrees, /*expandCanvas=*/true);
        }, {}, snapshot);
    }

    void stopAsync() noexcept {
        ++m_jobGeneration;
        const auto stopWatcher = [](auto*& watcher) {
            if (!watcher) return;
            QObject::disconnect(watcher, nullptr, nullptr, nullptr);
            watcher->cancel();
            watcher->waitForFinished();
            delete watcher;
            watcher = nullptr;
        };
        stopWatcher(m_transformWatcher);
        stopWatcher(m_losslessWatcher);
        m_pool.clear();
        m_pool.waitForDone();
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::IEditOperationRegistry* m_registry = nullptr;
    geometry::CropRotateOperation   m_cropRotateOp;
    QStringList                     m_commandIds;
    QThreadPool                     m_pool;
    QFutureWatcher<QImage>*         m_transformWatcher = nullptr;
    QFutureWatcher<LosslessResult>* m_losslessWatcher = nullptr;
    quint64                         m_jobGeneration = 0;
};

QString jpegtranPath() {
#ifdef Q_OS_WIN
    const QString bundled = QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("jpegtran.exe"));
    if (QFileInfo::exists(bundled)) return bundled;
#  ifdef JANUS_JPEGTRAN_EXECUTABLE
    const QString configured = QString::fromUtf8(JANUS_JPEGTRAN_EXECUTABLE);
    if (!configured.isEmpty() && QFileInfo::exists(configured)) return configured;
#  endif
    return {};
#else
    const QString appLocal = QDir(QCoreApplication::applicationDirPath())
                                 .absoluteFilePath(QStringLiteral("jpegtran"));
    if (QFileInfo(appLocal).isExecutable()) return appLocal;

    const QString pluginLocal = QDir(QCoreApplication::applicationDirPath())
                                    .absoluteFilePath(QStringLiteral("plugins/com.janus.geometry/jpegtran"));
    if (QFileInfo(pluginLocal).isExecutable()) return pluginLocal;

    const QString onPath = QStandardPaths::findExecutable(QStringLiteral("jpegtran"));
    if (!onPath.isEmpty()) return onPath;

#  ifdef JANUS_JPEGTRAN_EXECUTABLE
    const QString configured = QString::fromUtf8(JANUS_JPEGTRAN_EXECUTABLE);
    if (!configured.isEmpty()) {
        const QFileInfo fi(configured);
        if (fi.exists() && fi.isExecutable()) return configured;
    }
#  endif
    return {};
#endif
}

LosslessResult rotateJpegLosslessDispatch(const QString& tool, const QString& path, int degrees) {
    if (janus::geometry::hasTurboJpegSupport()) {
        const auto res = janus::geometry::rotateJpegLosslessInProcess(path, degrees);
        if (res.ok || tool.isEmpty()) return {res.ok, res.error};
    }
    if (!tool.isEmpty()) return rotateJpegFile(tool, path, degrees);
    return {false, QStringLiteral("No lossless JPEG rotation backend available")};
}

}  // namespace

JANUS_PLUGIN_EXPORT(GeometryPlugin)
