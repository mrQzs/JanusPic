#include <QCoreApplication>
#include "AnnotationDoc.h"
#include "AnnotationDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QDialog>
#include <QImage>
#include <QInputDialog>
#include <QRect>
#include <QStringList>
#include <utility>

namespace {

class AnnotationPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.annotation");
        m.name      = QStringLiteral("Annotation");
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

        registerShape(QStringLiteral("com.janus.annotation.rect"),
                      qtTrId("标注：矩形（框选）"),
                      QStringLiteral("Ctrl+Alt+1"), annotation::Type::Rect);
        registerShape(QStringLiteral("com.janus.annotation.ellipse"),
                      qtTrId("标注：椭圆（框选）"),
                      QStringLiteral("Ctrl+Alt+2"), annotation::Type::Ellipse);
        registerShape(QStringLiteral("com.janus.annotation.arrow"),
                      qtTrId("标注：箭头（框选）"),
                      QStringLiteral("Ctrl+Alt+3"), annotation::Type::Arrow);
        registerShape(QStringLiteral("com.janus.annotation.line"),
                      qtTrId("标注：直线（框选）"), QString(),
                      annotation::Type::Line);
        registerText();

        // 标注工作台：可视化多工具标注（矩形/椭圆/箭头/直线/画笔/文字 + 颜色/线宽/填充）。
        {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.annotation.workbench");
            cmd.title   = qtTrId("标注工作台...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onWorkbench(); };
            if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << cmd.id;
        }

        registerSimple(QStringLiteral("com.janus.annotation.undo"),
                       qtTrId("撤销编辑"), QStringLiteral("Ctrl+Alt+Shift+Z"),
                       [this]() { if (m_edit) m_edit->undo(); });
        registerSimple(QStringLiteral("com.janus.annotation.redo"),
                       qtTrId("重做编辑"), QString(),
                       [this]() { if (m_edit) m_edit->redo(); });

        // The workbench owns vector undo; applied pixels use EditorSession.
        return !m_commandIds.isEmpty();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        m_commandIds.clear();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void registerShape(const QString& id, const QString& title,
                       const QString& shortcut, annotation::Type type) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, type]() { beginShape(type); };
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void registerText() {
        janus::plugin::Command cmd;
        cmd.id      = QStringLiteral("com.janus.annotation.text");
        cmd.title   = qtTrId("标注：文字（框选定位）");
        cmd.anchor  = QStringLiteral("main_menu/plugins");
        cmd.trigger = [this]() { beginText(); };
        if (m_ctx->commands()->registerCommand(cmd))
            m_commandIds << cmd.id;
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

    void commitAdd(const annotation::Item& item) {
        const auto snapshot = m_edit->captureSnapshot();
        if (!snapshot.isValid()) return;
        annotation::Document after;
        after.add(item);
        m_edit->applyRaster(after.flatten(snapshot.image), qtTrId("标注"), QString(), snapshot.version);
    }

    // 打开标注工作台对话框；应用后把扁平化结果作为单个撤销单元压栈。
    void onWorkbench() {
        if (!m_edit) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage before = snapshot.image;
        if (before.isNull()) return;
        annotation::AnnotationDialog dlg(before, janus::uikit::hostWindowParent(m_ctx));
        m_edit->adoptEditorDialog(&dlg);   // 片2:可见期品红,exec 返回析构自动回青
        if (dlg.exec() != QDialog::Accepted) return;
        const QImage after = dlg.result();
        if (after.isNull() || after == before) return;
        m_edit->applyRaster(after, qtTrId("标注 · %1 个图层").arg(dlg.document()->count()), QString(),
                            snapshot.version);
    }

    void beginShape(annotation::Type type) {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        m_edit->setRegionSelectionHint(qtTrId("标注"), qtTrId("拖动绘制，松开即放下"),
                                       QStringLiteral("annotate"), 2);
        m_edit->beginRegionSelection(0.0, [this, type](const QRect& rect) {
            if (!rect.isValid()) return;   // Esc 取消
            annotation::Item it;
            it.type = type;
            it.color = QColor(220, 30, 30);
            it.lineWidth = 3;
            if (type == annotation::Type::Arrow || type == annotation::Type::Line)
                it.points = {rect.topLeft(), rect.bottomRight()};   // 对角线为线段
            else
                it.points = {rect.topLeft(), rect.bottomRight()};   // 矩形/椭圆为对角框
            commitAdd(it);
        });
    }

    void beginText() {
        if (!m_edit) return;
        const auto snapshot = m_edit->captureSnapshot();
        if (!snapshot.isValid()) return;
        bool ok = false;
        const QString text = QInputDialog::getText(
            janus::uikit::hostWindowParent(m_ctx), qtTrId("文字标注"), qtTrId("内容:"),
            QLineEdit::Normal, QString(), &ok);
        if (!ok || text.isEmpty() || !m_edit->isCurrent(snapshot.version)) return;
        m_edit->setRegionSelectionHint(qtTrId("文字标注"), qtTrId("框高决定字号，松开即放下"),
                                       QStringLiteral("type"), 2);
        m_edit->beginRegionSelection(0.0, [this, text](const QRect& rect) {
            if (!rect.isValid()) return;
            annotation::Item it;
            it.type = annotation::Type::Text;
            it.text = text;
            it.color = QColor(220, 30, 30);
            it.fontPointSize = qMax(8, rect.height());   // 框高决定字号
            it.points = {QPoint(rect.left(), rect.bottom())};   // 基线左端
            commitAdd(it);
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    QStringList                     m_commandIds;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AnnotationPlugin)
