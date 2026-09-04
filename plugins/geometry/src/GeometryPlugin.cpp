#include "GeometryEngine.h"
#include "CropRotateDialog.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QInputDialog>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QUndoCommand>
#include <QUndoStack>
#include <QtConcurrentRun>

#include <functional>
#include <utility>

namespace {

// jpegtran 随 geometry 插件部署到 exe 目录（CMake POST_BUILD）。
QString jpegtranPath() {
    return QDir(QCoreApplication::applicationDirPath())
        .absoluteFilePath(QStringLiteral("jpegtran.exe"));
}

// 一次几何变换的撤销单元：保存前后整图（Tier 1 图幅下内存可接受）。
class TransformCommand final : public QUndoCommand {
public:
    TransformCommand(janus::ui::IImageEditUiService* edit,
                     QImage before, QImage after, const QString& text)
        : m_edit(edit), m_before(std::move(before)), m_after(std::move(after)) {
        setText(text);
    }
    void undo() override { if (m_edit) m_edit->applyImage(m_before); }
    void redo() override { if (m_edit) m_edit->applyImage(m_after); }

private:
    janus::ui::IImageEditUiService* m_edit;
    QImage m_before;
    QImage m_after;
};

struct LosslessResult {
    bool ok = false;
    QString error;
};

LosslessResult rotateJpegFile(const QString& tool, const QString& path,
                              int degrees) {
    const QFileInfo sourceInfo(path);
    QTemporaryFile tmp(sourceInfo.absolutePath() + QStringLiteral("/.") +
                       sourceInfo.fileName() + QStringLiteral(".janus-jt-XXXXXX"));
    if (!tmp.open()) return {false, QStringLiteral("无法创建临时文件")};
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
        return {false, QStringLiteral("无法读取 jpegtran 输出")};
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
        m.abi       = QStringLiteral("janus-plugin-2.2");
        m.category  = QStringLiteral("edit");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        m_edit = m_ctx->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;
        m_pool.setMaxThreadCount(1);

        // 快捷键留 Ctrl+Alt 区避免与内核显示级旋转冲突；用户可经 P08 重绑。
        registerTransform(QStringLiteral("com.janus.geometry.rotate90"),
                          QStringLiteral("顺时针旋转 90°"), QStringLiteral("Ctrl+Alt+Right"),
                          [](const QImage& img) { return geometry::rotateQuarter(img, 1); });
        registerTransform(QStringLiteral("com.janus.geometry.rotate270"),
                          QStringLiteral("逆时针旋转 90°"), QStringLiteral("Ctrl+Alt+Left"),
                          [](const QImage& img) { return geometry::rotateQuarter(img, 3); });
        registerTransform(QStringLiteral("com.janus.geometry.rotate180"),
                          QStringLiteral("旋转 180°"), QString(),
                          [](const QImage& img) { return geometry::rotateQuarter(img, 2); });
        registerTransform(QStringLiteral("com.janus.geometry.flip-h"),
                          QStringLiteral("水平翻转"), QStringLiteral("Ctrl+Alt+H"),
                          [](const QImage& img) { return geometry::flipHorizontal(img); });
        registerTransform(QStringLiteral("com.janus.geometry.flip-v"),
                          QStringLiteral("垂直翻转"), QStringLiteral("Ctrl+Alt+V"),
                          [](const QImage& img) { return geometry::flipVertical(img); });

        // 交互式裁剪：自由 / 1:1 / 4:3 / 16:9（圈选 Rubber Band，比例锁定）。
        registerCrop(QStringLiteral("com.janus.geometry.crop-free"),
                     QStringLiteral("裁剪（自由）..."), 0.0);
        registerCrop(QStringLiteral("com.janus.geometry.crop-1-1"),
                     QStringLiteral("裁剪 1:1..."), 1.0);
        registerCrop(QStringLiteral("com.janus.geometry.crop-4-3"),
                     QStringLiteral("裁剪 4:3..."), 4.0 / 3.0);
        registerCrop(QStringLiteral("com.janus.geometry.crop-16-9"),
                     QStringLiteral("裁剪 16:9..."), 16.0 / 9.0);

        // 裁剪/旋转工作台：可视化裁剪框 + 比例预设 + 校正角 + 旋转翻转，一次合成应用。
        {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.geometry.crop-rotate");
            cmd.title   = QStringLiteral("裁剪 / 旋转工作台...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onCropRotateWorkbench(); };
            m_ctx->commands()->registerCommand(cmd);
            m_commandIds << cmd.id;
        }

        if (geometry::arbitraryRotationSupported()) {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.geometry.rotate-arbitrary");
            cmd.title   = QStringLiteral("任意角度旋转...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onRotateArbitrary(); };
            m_ctx->commands()->registerCommand(cmd);
            m_commandIds << cmd.id;
        }

        registerSimple(QStringLiteral("com.janus.geometry.undo"),
                       QStringLiteral("撤销变换"), QStringLiteral("Ctrl+Alt+Z"),
                       [this]() { m_undo.undo(); });
        registerSimple(QStringLiteral("com.janus.geometry.redo"),
                       QStringLiteral("重做变换"), QStringLiteral("Ctrl+Alt+Y"),
                       [this]() { m_undo.redo(); });

        // P11 切片 4：无损 JPEG 旋转（jpegtran，文件级，免重编码）。
        // 工具不存在的构建不注册命令。
        if (QFile::exists(jpegtranPath())) {
            registerSimple(QStringLiteral("com.janus.geometry.lossless-90"),
                           QStringLiteral("无损旋转 JPEG 90°（文件）"), QString(),
                           [this]() { onLosslessRotate(90); });
            registerSimple(QStringLiteral("com.janus.geometry.lossless-270"),
                           QStringLiteral("无损旋转 JPEG -90°（文件）"), QString(),
                           [this]() { onLosslessRotate(270); });
            registerSimple(QStringLiteral("com.janus.geometry.lossless-180"),
                           QStringLiteral("无损旋转 JPEG 180°（文件）"), QString(),
                           [this]() { onLosslessRotate(180); });
        }

        // 文档切换/关闭后，撤销栈里的前后图属于旧文档，必须清空。
        if (auto* bus = m_ctx->eventBus()) {
            const auto clear = [this](const QVariantMap&) {
                ++m_jobGeneration;
                m_undo.clear();
            };
            m_subs << bus->subscribe(
                QString::fromUtf8(janus::core::topics::kDocumentOpened), clear);
            m_subs << bus->subscribe(
                QString::fromUtf8(janus::core::topics::kDocumentClosed), clear);
        }
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->eventBus()) {
            for (auto id : std::as_const(m_subs)) m_ctx->eventBus()->unsubscribe(id);
        }
        m_subs.clear();
        if (m_ctx && m_ctx->commands()) {
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        }
        m_commandIds.clear();
        stopAsync();
        m_undo.clear();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void registerTransform(const QString& id, const QString& title, const QString& shortcut,
                           std::function<QImage(const QImage&)> op) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, title, op = std::move(op)]() { applyTransform(title, op); };
        m_ctx->commands()->registerCommand(cmd);
        m_commandIds << id;
    }

    void registerCrop(const QString& id, const QString& title, double aspect) {
        janus::plugin::Command cmd;
        cmd.id      = id;
        cmd.title   = title;
        cmd.anchor  = QStringLiteral("main_menu/plugins");
        cmd.trigger = [this, aspect]() {
            if (!m_edit) return;
            m_edit->beginRegionSelection(aspect, [this](const QRect& rect) {
                if (!rect.isValid()) return;   // Esc 取消
                applyTransform(QStringLiteral("裁剪"), [rect](const QImage& img) {
                    return geometry::crop(img, rect);
                });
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

    void applyTransform(const QString& title,
                        std::function<QImage(const QImage&)> op,
                        std::function<void()> afterApply = {}) {
        if (!m_edit || !m_ctx || m_transformWatcher || m_losslessWatcher) return;
        auto* doc = m_ctx->document();
        if (!doc || !doc->isOpen()) return;
        const QImage before = m_edit->currentImage();
        if (before.isNull()) return;
        const QString path = doc->currentPath();
        const int page = doc->currentPage();
        const qint64 sourceKey = before.cacheKey();
        const quint64 generation = ++m_jobGeneration;

        auto* watcher = new QFutureWatcher<QImage>();
        m_transformWatcher = watcher;
        QObject::connect(
            watcher, &QFutureWatcher<QImage>::finished, watcher,
            [this, watcher, before, title, path, page, sourceKey, generation,
             afterApply = std::move(afterApply)]() mutable {
                QImage after;
                try { after = watcher->future().takeResult(); } catch (...) {}
                if (m_transformWatcher == watcher) m_transformWatcher = nullptr;
                watcher->deleteLater();
                if (generation != m_jobGeneration || after.isNull() ||
                    !m_ctx || !m_edit)
                    return;
                auto* currentDoc = m_ctx->document();
                if (!currentDoc || !currentDoc->isOpen() ||
                    currentDoc->currentPath() != path ||
                    currentDoc->currentPage() != page ||
                    m_edit->currentImage().cacheKey() != sourceKey)
                    return;
                // push 时 QUndoStack 调一次 redo() → 在 GUI 线程应用结果。
                m_undo.push(new TransformCommand(m_edit, before,
                                                 std::move(after), title));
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

        doc->close();
        doc->invalidate(path);
        const quint64 generation = ++m_jobGeneration;
        auto* watcher = new QFutureWatcher<LosslessResult>();
        m_losslessWatcher = watcher;
        QObject::connect(
            watcher, &QFutureWatcher<LosslessResult>::finished, watcher,
            [this, watcher, path, generation] {
                LosslessResult result;
                try { result = watcher->future().takeResult(); }
                catch (...) { result.error = QStringLiteral("无损旋转异常"); }
                if (m_losslessWatcher == watcher) m_losslessWatcher = nullptr;
                watcher->deleteLater();
                if (generation != m_jobGeneration || !m_ctx) return;
                auto* currentDoc = m_ctx->document();
                if (!currentDoc || currentDoc->isOpen()) return;
                if (!result.ok)
                    qWarning("geometry: jpegtran 失败: %s", qPrintable(result.error));
                else
                    m_undo.clear();
                currentDoc->invalidate(path);
                currentDoc->open(path);   // 失败也恢复原图
            });
        const QString tool = jpegtranPath();
        watcher->setFuture(QtConcurrent::run(&m_pool, [tool, path, degrees] {
            janus::base::HeavyWorkPermit permit;
            return rotateJpegFile(tool, path, degrees);
        }));
    }

    // 打开裁剪/旋转工作台对话框；用户应用后把合成图作为一个撤销单元压栈。
    void onCropRotateWorkbench() {
        if (!m_edit) return;
        const QImage before = m_edit->currentImage();
        if (before.isNull()) return;
        geometry::CropRotateDialog dlg(before, QApplication::activeWindow());
        m_edit->adoptEditorDialog(&dlg);   // 片2:可见期品红,exec 返回析构自动回青
        if (dlg.exec() != QDialog::Accepted) return;
        const geometry::CropRotateModel model = *dlg.model();
        const bool saveAs = dlg.saveAsRequested();
        applyTransform(
            QStringLiteral("裁剪/旋转"),
            [model](const QImage& img) { return model.compose(img); },
            [this, saveAs] {
                // B3「应用并另存为…」:异步图像已应用后再弹另存为。
                if (saveAs && m_ctx && m_ctx->eventBus())
                    m_ctx->eventBus()->publish(
                        QString::fromUtf8(janus::core::topics::kSaveAsRequested));
            });
    }

    void onRotateArbitrary() {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        bool ok = false;
        const double degrees = QInputDialog::getDouble(
            QApplication::activeWindow(), QStringLiteral("任意角度旋转"),
            QStringLiteral("角度（顺时针为正，扩展画布容纳整图）:"),
            0.0, -360.0, 360.0, 1, &ok);
        if (!ok || qFuzzyIsNull(degrees)) return;
        applyTransform(QStringLiteral("任意角度旋转"), [degrees](const QImage& img) {
            return geometry::rotateArbitrary(img, degrees, /*expandCanvas=*/true);
        });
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
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QUndoStack                      m_undo;
    QStringList                     m_commandIds;
    QList<janus::plugin::IEventBus::SubscriptionId> m_subs;
    QThreadPool                     m_pool;
    QFutureWatcher<QImage>*         m_transformWatcher = nullptr;
    QFutureWatcher<LosslessResult>* m_losslessWatcher = nullptr;
    quint64                         m_jobGeneration = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(GeometryPlugin)
