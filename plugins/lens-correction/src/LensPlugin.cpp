#include "LensDialog.h"
#include "LensOperation.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ImageMetadata.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IEditOperation.h"
#include "janus/ui/IImageEditUiService.h"

#if JANUS_LENS_HAS_LIBRAW
#include <libraw/libraw.h>
#endif

#include <QApplication>
#include <QCoreApplication>
#include <QMainWindow>
#include <QPointer>
#include <QRegularExpression>

namespace {

constexpr auto kCommand = "com.janus.lens-correction.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    for (QWidget* widget : QApplication::topLevelWidgets())
        if (qobject_cast<QMainWindow*>(widget)) return widget;
    return nullptr;
}

double leadingNumber(const QString& text) {
    static const QRegularExpression re(QStringLiteral("([0-9]+(?:[.][0-9]+)?)"));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1).toDouble() : 0.0;
}

// EXIF 优先;读不到镜头(如 CR3)时用 LibRaw 只解析元数据(不解码像素)。
lens::ShotInfo readShot(const QString& path) {
    lens::ShotInfo shot;
    const janus::core::ImageMetadata meta = janus::core::readImageMetadata(path);
    shot.make = meta.cameraMake;
    shot.model = meta.cameraModel;
    shot.lens = meta.lens;
    shot.focal = leadingNumber(meta.focalLength);
    shot.aperture = leadingNumber(meta.fNumber);
#if JANUS_LENS_HAS_LIBRAW
    if (shot.lens.isEmpty()) {
        LibRaw raw;
#ifdef Q_OS_WIN
        const int status = raw.open_file(reinterpret_cast<const wchar_t*>(path.utf16()));
#else
        const int status = raw.open_file(path.toUtf8().constData());
#endif
        if (status == LIBRAW_SUCCESS) {
            shot.make = QString::fromLatin1(raw.imgdata.idata.normalized_make);
            shot.model = QString::fromLatin1(raw.imgdata.idata.normalized_model);
            shot.lens = QString::fromLatin1(raw.imgdata.lens.Lens);
            if (shot.focal <= 0) shot.focal = raw.imgdata.other.focal_len;
            if (shot.aperture <= 0) shot.aperture = raw.imgdata.other.aperture;
        }
    }
#endif
    return shot;
}

// B7-T6:按 EXIF 匹配内置 lensfun 镜头库,校正畸变 / 暗角 / 色差。
class LensPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata value;
        value.id = QStringLiteral("com.janus.lens-correction");
        value.name = QStringLiteral("Lens Correction");
        value.version = QStringLiteral("1.0.0");
        value.author = QStringLiteral("JanusPic");
        value.license = QStringLiteral("Apache-2.0");
        value.abi = QStringLiteral("janus-plugin-2.3");
        value.category = QStringLiteral("edit");
        value.lazy = false;
        value.load_mode = QStringLiteral("in-process");
        value.ui_anchors = {QStringLiteral("main_menu/plugins")};
        value.third_party = {QStringLiteral("lensfun database (CC BY-SA 3.0)")};
        value.permissions = {QStringLiteral("current-image-read")};
        return value;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!context || !context->commands() || !context->services()) return false;
        m_edit = context->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;
        m_op.setDialogFactory([this](const QImage& source, QWidget* parent) {
            return new lens::LensDialog(source, currentShot(), parent);
        });
        m_registry = context->services()->get<janus::ui::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;
        janus::plugin::Command command;
        command.id = QString::fromLatin1(kCommand);
        command.title = qtTrId("镜头校正…");
        command.anchor = QStringLiteral("main_menu/plugins");
        command.trigger = [this] { openDialog(); };
        return context->commands()->registerCommand(std::move(command));
    }

    void shutdown() override {
        if (m_context && m_context->commands())
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommand));
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    lens::ShotInfo currentShot() const {
        auto* doc = m_context ? m_context->document() : nullptr;
        return doc && doc->isOpen() ? readShot(doc->currentPath()) : lens::ShotInfo{};
    }

    void openDialog() {
        if (!m_edit || !m_context) return;
        if (m_dialog && !m_dialog->isVisible()) { delete m_dialog; m_dialog = nullptr; }
        if (m_dialog) { m_dialog->raise(); m_dialog->activateWindow(); return; }
        const auto snapshot = m_edit->captureSnapshot();
        if (snapshot.image.isNull()) return;
        const QImage source = snapshot.image;
        const auto version = snapshot.version;
        m_dialog = new lens::LensDialog(source, currentShot(), mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose);
        m_dialog->setWindowModality(Qt::WindowModal);
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog, [this, source, version] {
            if (!m_dialog || !m_edit || !m_edit->isCurrent(version)) return;
            const QVariantMap params = m_dialog->params();
            const QImage out = m_op.apply(source, params, nullptr);
            if (!out.isNull() && out != source) m_edit->applyOperation(m_op.id(), params, out, version);
        });
        m_edit->adoptEditorDialog(m_dialog);
        m_dialog->show();
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    janus::ui::IEditOperationRegistry* m_registry = nullptr;
    lens::LensOperation m_op;
    QPointer<lens::LensDialog> m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(LensPlugin)
