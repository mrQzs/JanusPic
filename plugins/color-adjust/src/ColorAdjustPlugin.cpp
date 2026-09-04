#include <QCoreApplication>
#include "ColorAdjustDialog.h"
#include "ColorAdjustEngine.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"
#include <QApplication>
#include <QImage>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>

namespace {

constexpr auto kCommandId    = "com.janus.color-adjust.dialog";
constexpr auto kPresetPrefix = "plugins/color-adjust/presets/";
constexpr auto kPresetIndex  = "plugins/color-adjust/presetNames";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

class ColorAdjustPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.color-adjust");
        m.name      = QStringLiteral("Color Adjust");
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

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("调色(&C)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+C");
        cmd.trigger  = [this]() { onColorAdjust(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    // 预设持久化：JSON 串存 ConfigStore，名称列表单独维护（QSettings 无法按前缀枚举）。
    void savePreset(const QString& name, const QString& json) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        cfg->set(QString::fromLatin1(kPresetPrefix) + name, json);
        QStringList names =
            cfg->get(QString::fromLatin1(kPresetIndex), QStringList{}).toStringList();
        if (!names.contains(name)) {
            names << name;
            cfg->set(QString::fromLatin1(kPresetIndex), names);
        }
        cfg->sync();
    }

    QStringList listPresets() const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        return cfg ? cfg->get(QString::fromLatin1(kPresetIndex), QStringList{}).toStringList()
                   : QStringList{};
    }

    QString readPreset(const QString& name) const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        return cfg ? cfg->get(QString::fromLatin1(kPresetPrefix) + name, QString{}).toString()
                   : QString{};
    }

    void onColorAdjust() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const QImage source = m_edit->currentImage();
        if (source.isNull()) return;
        // 已隐藏的对话框是 accept/close 后等待 deleteLater 的尸体：丢弃重建。
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        // 防陈旧应用：窗口模态 + accept 时校验文档未切换（resize 同款守卫）。
        // T8.2:守卫升级 (path, page) 元组——多页文档翻页同 path,仅 path
        // 比对会把旧页对话框结果应用到新页(设计 T8 §2.5 二审高2)。
        const QString openedFor = m_ctx->document()->currentPath();
        const int openedForPage = m_ctx->document()->currentPage();
        m_dialog = new ColorAdjustDialog(
            source,
            [this](const QString& name, const QString& json) { savePreset(name, json); },
            [this]() { return listPresets(); },
            [this](const QString& name) { return readPreset(name); },
            mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, source, openedFor, openedForPage]() {
            if (!m_dialog || !m_edit || !m_ctx) return;
            auto* doc = m_ctx->document();
            if (!doc || !doc->isOpen() || doc->currentPath() != openedFor ||
                doc->currentPage() != openedForPage) return;
            const color_adjust::Params p = m_dialog->params();
            if (!p.isIdentity()) {
                const QImage out = color_adjust::apply(source, p);
                if (!out.isNull()) m_edit->applyImage(out);
            }
            // B3「应用并另存为…」:即便参数为恒等(仅另存当前图)也尊重意图。
            if (m_dialog->saveAsRequested() && m_ctx->eventBus())
                m_ctx->eventBus()->publish(
                    QString::fromUtf8(janus::core::topics::kSaveAsRequested));
        });
        m_edit->adoptEditorDialog(m_dialog);   // 片2:可见期品红编辑态
        m_dialog->show();
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QPointer<ColorAdjustDialog>     m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ColorAdjustPlugin)
