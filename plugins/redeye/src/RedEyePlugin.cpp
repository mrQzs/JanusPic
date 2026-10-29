#include <QCoreApplication>
#include "RedEyeEngine.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IEditOperation.h"
#include "janus/ui/IImageEditUiService.h"
#include <QApplication>
#include <QImage>
#include <QMainWindow>
#include <QRect>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {

// B7-T4:去红眼记成参数步骤(圆心、半径、强度,外加当时的输入尺寸)。前面的步骤改了尺寸时
// 按比例换算位置——缩放能对上;前面的裁剪改了原点就对不上,那时只会在错的位置找不到红眼。
class RedEyeOperation final : public janus::ui::IEditOperation {
public:
    static QVariantMap toParams(QPoint center, int radius, int strengthPercent, QSize input) {
        return {{QStringLiteral("x"), center.x()}, {QStringLiteral("y"), center.y()},
                {QStringLiteral("r"), radius}, {QStringLiteral("strength"), strengthPercent},
                {QStringLiteral("srcW"), input.width()}, {QStringLiteral("srcH"), input.height()}};
    }
    QString id() const override { return QStringLiteral("redeye.fix"); }
    int version() const override { return 1; }
    QString title() const override { return qtTrId("去红眼"); }
    QString summarize(const QVariantMap&) const override { return {}; }
    QVariantMap upgrade(const QVariantMap& params, int fromVersion) const override {
        return fromVersion == version() ? params : QVariantMap{};
    }
    QImage apply(const QImage& input, const QVariantMap& p, const std::atomic_bool*) const override {
        const QSize recorded(p.value(QStringLiteral("srcW")).toInt(), p.value(QStringLiteral("srcH")).toInt());
        const double sx = recorded.isEmpty() ? 1.0 : double(input.width()) / recorded.width();
        const double sy = recorded.isEmpty() ? 1.0 : double(input.height()) / recorded.height();
        const QPoint center(int(std::lround(p.value(QStringLiteral("x")).toInt() * sx)),
                            int(std::lround(p.value(QStringLiteral("y")).toInt() * sy)));
        const int radius = std::max(1, int(std::lround(p.value(QStringLiteral("r")).toInt() * std::min(sx, sy))));
        return redeye::correct(input, center, radius, p.value(QStringLiteral("strength"), 100).toInt() / 100.0);
    }
    void edit(const QImage&, const QVariantMap&, QWidget*, std::function<void(const QVariantMap&)>) const override {}
    bool canEdit() const override { return false; }
};

// B6-09:把一键命令的结果交给主窗口画布顶部的反馈条(没有该入口时静默)。
void editFeedback(const char* kind, const QString& title, const QString& detail = {},
                  const QString& commandId = {}) {
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (!qobject_cast<QMainWindow*>(w)) continue;
        if (QMetaObject::invokeMethod(w, "showEditFeedback",
                                      Q_ARG(QString, QString::fromLatin1(kind)),
                                      Q_ARG(QString, title), Q_ARG(QString, detail),
                                      Q_ARG(QString, commandId)))
            return;
    }
}

class RedEyePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.redeye");
        m.name      = QStringLiteral("Red-Eye Removal");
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
        m_edit = m_ctx->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;
        m_registry = m_ctx->services()->get<janus::ui::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        registerSimple(QStringLiteral("com.janus.redeye.fix"),
                       qtTrId("红眼消除（框选眼睛）"),
                       QStringLiteral("Ctrl+Alt+E"), [this]() { beginFix(); });
        registerSimple(QStringLiteral("com.janus.redeye.undo"),
                       qtTrId("撤销编辑"), QString(),
                       [this]() { if (m_edit) m_edit->undo(); });
        registerSimple(QStringLiteral("com.janus.redeye.redo"),
                       qtTrId("重做编辑"), QString(),
                       [this]() { if (m_edit) m_edit->redo(); });

        return !m_commandIds.isEmpty();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        m_commandIds.clear();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    int strengthPercent() const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const int v = cfg ? cfg->get(QStringLiteral("plugins/redeye/strength"), 100).toInt() : 100;
        return std::clamp(v, 0, 100);
    }

    void registerSimple(const QString& id, const QString& title,
                        const QString& shortcut, std::function<void()> fn) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = std::move(fn);
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void beginFix() {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        m_edit->setRegionSelectionHint(qtTrId("红眼消除"), qtTrId("框住双眼，松开即修正"),
                                       QStringLiteral("redeye"), 1);
        m_edit->beginRegionSelection(0.0, [this](const QRect& rect) {
            if (!rect.isValid()) return;   // Esc 取消
            const auto snapshot = m_edit->captureSnapshot();
            const QImage before = snapshot.image;
            if (before.isNull()) return;
            // 框选区域的内切圆为红眼范围。
            const QPoint center = rect.center();
            const int radius = std::max(1, std::min(rect.width(), rect.height()) / 2);
            const QVariantMap params = RedEyeOperation::toParams(center, radius, strengthPercent(), before.size());
            const QImage after = m_op.apply(before, params, nullptr);
            if (after.isNull() || after == before) {   // 无红眼可改
                editFeedback("nochange", qtTrId("未检测到红眼"), qtTrId("图片没有变化"),
                             QStringLiteral("com.janus.redeye.fix"));
                return;
            }
            if (m_edit->applyOperation(m_op.id(), params, after, snapshot.version))
                editFeedback("applied", qtTrId("红眼消除"));
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QStringList                     m_commandIds;
    janus::ui::IEditOperationRegistry* m_registry = nullptr;
    RedEyeOperation                 m_op;
};

}  // namespace

JANUS_PLUGIN_EXPORT(RedEyePlugin)
